// SPDX-License-Identifier: MPL-2.0
#include "UpdateChecker.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>
#include <memory>

namespace {
constexpr qint64 kMaxApiBytes = 2 * 1024 * 1024;
constexpr qint64 kMaxChecksumBytes = 64 * 1024;
constexpr qint64 kMaxInstallerBytes = 1024LL * 1024 * 1024;  // 1 GiB trần an toàn
}  // namespace

UpdateChecker::UpdateChecker(QObject* parent) : QObject(parent), m_nam(new QNetworkAccessManager(this)) {}

QString UpdateChecker::latestApiUrl() {
    return QStringLiteral("https://api.github.com/repos/dungmao2023-art/DUngoff/releases/latest");
}

QNetworkReply* UpdateChecker::get(const QUrl& u) {
    QNetworkRequest rq(u);
    rq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("DungOffice/%1").arg(QCoreApplication::applicationVersion()));
    rq.setRawHeader("Accept", "application/vnd.github+json");
    rq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    rq.setTransferTimeout(30000);
    return m_nam->get(rq);
}

void UpdateChecker::cancel() {
    if (m_reply) m_reply->abort();
}

void UpdateChecker::checkLatest() {
    m_reply = get(QUrl(latestApiUrl()));
    QNetworkReply* r = m_reply;
    connect(r, &QNetworkReply::finished, this, [this, r] {
        r->deleteLater();
        if (m_reply == r) m_reply = nullptr;
        if (r->error() != QNetworkReply::NoError) {
            emit checked({}, false, tr("Không kết nối được máy chủ phát hành: %1").arg(r->errorString()));
            return;
        }
        if (!update::isTrustedUrl(r->url())) {
            emit checked({}, false, tr("Phản hồi đến từ địa chỉ không tin cậy, đã bỏ qua."));
            return;
        }
        const QByteArray body = r->read(kMaxApiBytes + 1);
        if (body.size() > kMaxApiBytes) { emit checked({}, false, tr("Phản hồi quá lớn, đã bỏ qua.")); return; }
        const update::Release rel = update::parseRelease(body);
        if (!rel.ok) { emit checked(rel, false, rel.error); return; }
        if (rel.draft) { emit checked(rel, false, tr("Bản phát hành chưa công bố, bỏ qua.")); return; }
        QString err;
        const bool newer = update::isNewer(QCoreApplication::applicationVersion(), rel.version, &err);
        emit checked(rel, newer, err);
    });
}

void UpdateChecker::prepareRecovery(){
    if(m_reply){emit failed(tr("Đang có một lượt tải."));return;}
    const auto version=QCoreApplication::applicationVersion();
    if(!update::safeReleaseSegment(version)||!update::parseVersion(version).pre.isEmpty()){
        emit failed(tr("Không có phiên bản chính thức hợp lệ để chuẩn bị phục hồi."));return;
    }
    const QUrl api(QStringLiteral("https://api.github.com/repos/dungmao2023-art/DUngoff/releases/tags/v")+version);
    m_reply=get(api);
    auto* reply=m_reply;
    connect(reply,&QNetworkReply::finished,this,[this,reply,api,version]{
        reply->deleteLater();
        if(m_reply==reply)m_reply=nullptr;
        if(reply->error()!=QNetworkReply::NoError||reply->url()!=api){
            emit failed(tr("Không tìm được release chính thức đúng phiên bản %1.").arg(version));return;
        }
        const auto body=reply->read(kMaxApiBytes+1);
        if(body.size()>kMaxApiBytes){emit failed(tr("Phản hồi release quá lớn."));return;}
        const auto release=update::parseRelease(body);
        if(!update::matchesRecoveryRelease(release,version)){
            emit failed(tr("Release không có bộ cài và SHA-256 đúng phiên bản đang dùng."));return;
        }
        downloadAndVerify(release);
    });
}

void UpdateChecker::downloadAndVerify(const update::Release& rel,bool templatesOnly) {
    if(m_reply){emit failed(tr("Đang có một lượt tải."));return;}
    if(!rel.ok||rel.draft||rel.prerelease||!update::safeReleaseSegment(rel.version)){emit failed(tr("Bản phát hành không hợp lệ."));return;}
    const auto installed=update::parseVersion(QCoreApplication::applicationVersion());
    const auto requested=update::parseVersion(rel.version);
    if(!templatesOnly&&(!installed.valid||!requested.valid||update::compare(requested,installed)<0)){
        emit failed(tr("Update/Repair không tự hạ phiên bản."));return;
    }
    const update::Asset inst = templatesOnly?update::findDesignPack(rel):update::findInstaller(rel);
    if (inst.name.isEmpty()) { emit failed(tr("Bản phát hành không có gói được yêu cầu.")); return; }
    const update::Asset sum = update::findChecksumAsset(rel, inst.name);
    if (sum.name.isEmpty()) { emit failed(tr("Bản phát hành KHÔNG có tệp checksum SHA-256 nên không tải để cài. Hãy tải thủ công từ trang phát hành.")); return; }
    m_reply = get(QUrl(sum.url));
    QNetworkReply* r = m_reply;
    connect(r, &QNetworkReply::finished, this, [this, r, rel, inst, sum] {
        r->deleteLater();
        if (m_reply == r) m_reply = nullptr;
        if (r->error() != QNetworkReply::NoError) { emit failed(tr("Không tải được tệp checksum: %1").arg(r->errorString())); return; }
        if (!update::isTrustedUrl(r->url())) { emit failed(tr("Tệp checksum đến từ địa chỉ không tin cậy.")); return; }
        const QByteArray body = r->read(kMaxChecksumBytes + 1);
        if (body.size() > kMaxChecksumBytes) { emit failed(tr("Tệp checksum quá lớn.")); return; }
        QString err;
        // A bare digest is meaningful only in the checksum asset dedicated
        // to this exact filename, never in an aggregate SHA256SUMS file.
        const bool dedicated=sum.name.compare(inst.name+QStringLiteral(".sha256"),Qt::CaseInsensitive)==0;
        const QString checksum=QString::fromUtf8(body);
        const QString hex=update::expectedHash(checksum,inst.name,&err,dedicated);
        if (hex.isEmpty()) { emit failed(err); return; }
        startDownload(rel, inst, hex);
    });
}

void UpdateChecker::startDownload(const update::Release& rel, const update::Asset& inst, const QString& expectedHex) {
    const auto data=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if(data.isEmpty()||!update::safeReleaseSegment(rel.version)||!update::safeAssetName(inst.name)){emit failed(tr("Đường dẫn tải không hợp lệ."));return;}
    const QString base = data + QStringLiteral("/updates/") + rel.version;
    if (!QDir().mkpath(base)) { emit failed(tr("Không tạo được thư mục tải: %1").arg(base)); return; }
    const QFileInfo folder(base);
    if(folder.isSymLink()||folder.isJunction()||QDir::cleanPath(folder.canonicalFilePath()).compare(QDir::cleanPath(folder.absoluteFilePath()),Qt::CaseInsensitive)!=0){emit failed(tr("Thư mục tải không an toàn."));return;}
    const QString dest = base + QLatin1Char('/') + inst.name;  // tên đã được parseRelease loại ký tự đường dẫn
    const QFileInfo cached(dest);
    if(cached.isSymLink()||cached.isJunction()||(cached.exists()&&!cached.isFile())){
        emit failed(tr("Đích tải không an toàn."));return;
    }
    const bool isPack=inst.name==QStringLiteral("DungOffice-Templates-ppt-offline-design.zip");
    const qint64 limit=isPack?64LL*1024*1024:kMaxInstallerBytes;
    // expectedHex comes from the current release checksum request, not the
    // local receipt. A valid cached package can be reused for Repair offline
    // after this network verification without downloading the full binary again.
    if(cached.isFile()&&cached.size()>0&&cached.size()<=limit&&
       (inst.size<=0||cached.size()==inst.size)&&update::verifyFile(dest,expectedHex,nullptr)){
        if(isPack){emit templatesVerified(dest,expectedHex);return;}
        QString error;
        if(!update::saveInstallerReceipt(dest,expectedHex,&error)){
            emit failed(error.isEmpty()?tr("Không lưu được SHA-256 dự phòng."):error);return;
        }
        emit verified(dest,expectedHex);return;
    }
    m_reply = get(QUrl(inst.url));
    QNetworkReply* r = m_reply;
    auto* out = new QSaveFile(dest, r);
    if (!out->open(QIODevice::WriteOnly)) {m_reply=nullptr;r->abort();r->deleteLater();emit failed(tr("Không ghi được tệp tải về."));return;}
    auto total = std::make_shared<qint64>(0);
    auto digest=std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    connect(r, &QNetworkReply::downloadProgress, this, [this](qint64 d, qint64 t) { emit progress(d, t); });
    connect(r, &QNetworkReply::readyRead, r, [r, out, total, limit, digest, this] {
        const QByteArray chunk = r->readAll();
        *total += chunk.size();
        if (*total > limit) { r->abort(); return; }
        digest->addData(chunk);
        if (out->write(chunk) != chunk.size()) r->abort();
    });
    connect(r, &QNetworkReply::finished, this, [this, r, out, dest, expectedHex, total,limit,isPack,digest] {
        r->deleteLater();
        if (m_reply == r) m_reply = nullptr;
        if (r->error() != QNetworkReply::NoError || *total > limit) {
            out->cancelWriting();
            emit failed(*total > limit ? tr("Tệp tải về quá lớn, đã huỷ.") : tr("Tải bộ cài thất bại: %1").arg(r->errorString()));
            return;
        }
        if (!update::isTrustedUrl(r->url())) { out->cancelWriting(); emit failed(tr("Bộ cài đến từ địa chỉ không tin cậy.")); return; }
        if(QString::fromLatin1(digest->result().toHex())!=expectedHex.toLower()){
            out->cancelWriting();emit failed(tr("SHA-256 của gói tải không khớp. Gói cũ không bị thay thế."));return;
        }
        if (!out->commit()) { emit failed(tr("Không lưu được bộ cài.")); return; }
        QString err;
        if (!update::verifyFile(dest, expectedHex, &err)) {
            QFile::remove(dest);  // không giữ tệp không khớp
            emit failed(err);
            return;
        }
        if(isPack)emit templatesVerified(dest,expectedHex);
        else {
            if(!update::saveInstallerReceipt(dest,expectedHex,&err)){
                emit failed(err.isEmpty()?tr("Bộ cài đã tải nhưng chưa lưu được SHA-256 dự phòng."):err);
                return;
            }
            emit verified(dest,expectedHex);
        }
    });
}
