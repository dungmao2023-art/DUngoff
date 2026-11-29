// SPDX-License-Identifier: MPL-2.0
#include "EngineHost.h"
#include "ExitTrace.h"
#include "ppt/PptTransition.h"
#include "ppt/SlideNavigation.h"
#include "tools/filetools/ZipLite.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

EngineHost& EngineHost::instance() {
    static EngineHost h;
    return h;
}

EngineHost::~EngineHost() {
    exittrace::log("EngineHost: bắt đầu huỷ engine (lok destroy)");
    m_engine.reset();
    exittrace::log("EngineHost: huỷ engine xong");
}

static bool hasLokLibrary(const QString& dir) {
    QDir d(dir);
#ifdef Q_OS_WIN
    return d.exists(QStringLiteral("sofficeapp.dll")) || d.exists(QStringLiteral("mergedlo.dll"));
#else
    return d.exists(QStringLiteral("libsofficeapp.so")) || d.exists(QStringLiteral("libmergedlo.so"));
#endif
}

QString EngineHost::findRuntime() {
    QStringList candidates;
    const QString env = qEnvironmentVariable("DUNG_LO_PROGRAM");
    if (!env.isEmpty()) candidates << env;
    const QString appDir = QCoreApplication::applicationDirPath();
    candidates << appDir + QStringLiteral("/engine/program") << appDir + QStringLiteral("/../engine/program");
#ifdef Q_OS_WIN
    candidates << QStringLiteral("C:/Program Files/LibreOffice/program");
#else
    candidates << QStringLiteral("/usr/lib/libreoffice/program") << QStringLiteral("/usr/lib64/libreoffice/program");
    for (const QString& o : QDir(QStringLiteral("/opt")).entryList({QStringLiteral("libreoffice*")}, QDir::Dirs))
        candidates << QStringLiteral("/opt/") + o + QStringLiteral("/program");
#endif
    for (const QString& c : candidates)
        if (hasLokLibrary(c)) return QDir::cleanPath(QFileInfo(c).absoluteFilePath());
    return {};
}

bool EngineHost::start() {
    if (m_engine) return true;
    m_programDir = findRuntime();
    if (m_programDir.isEmpty()) {
        m_error = tr("Không tìm thấy bộ engine tài liệu (thư mục engine/program). "
                     "Hãy cài lại Dũng Office.");
        return false;
    }
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    // Thư mục tạm riêng cho tiến trình này; dọn các thư mục tạm cũ hơn 2 ngày của phiên trước.
    QDir workRoot(base + QStringLiteral("/work"));
    workRoot.mkpath(QStringLiteral("."));
    for (const QFileInfo& fi : workRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (fi.lastModified().daysTo(QDateTime::currentDateTime()) >= 2) QDir(fi.absoluteFilePath()).removeRecursively();
    const QString work = workRoot.filePath(QStringLiteral("%1-%2").arg(QCoreApplication::applicationPid())
                                               .arg(QDateTime::currentMSecsSinceEpoch()));
    // Từ điển chính tả tiếng Việt (GPL, thành phần cài riêng): nếu có, engine dùng; nếu không, ứng dụng vẫn chạy bình thường.
    dung::Engine::setViDictionaryDir(toPath(QCoreApplication::applicationDirPath() + QStringLiteral("/dictionaries/vi")));
    std::string err;
    m_engine = dung::Engine::create(toPath(m_programDir), toPath(base + QStringLiteral("/profile")), toPath(work), &err);
    if (!m_engine) {
        m_error = qs(err);
        return false;
    }
    emit started();
    return true;
}

QString EngineHost::versionText() const {
    if (!m_engine) return {};
    const QJsonObject o = QJsonDocument::fromJson(QByteArray::fromStdString(m_engine->versionInfo())).object();
    return tr("Engine LibreOffice %1%2").arg(o.value(QStringLiteral("ProductVersion")).toString(),
                                             o.value(QStringLiteral("ProductExtension")).toString());
}

std::unique_ptr<dung::Document> EngineHost::open(const QString& path, QString* error) {
    if (!start()) { if (error) *error = m_error; return nullptr; }
    std::string err;
    auto d = m_engine->open(toPath(path), &err);
    if (!d && error) *error = qs(err);
    if(d&&d->kind()==dung::DocKind::Presentation){
        const auto imported=QString::fromStdString(dung::toUtf8(d->workingCopy()));
        if(imported.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive)){
            QString why;
            const auto entries=ppttransition::slideEntries(imported,&why);
            ft::ZipReader zip;
            int morphs=0;
            bool complete=!entries.isEmpty()&&entries.size()==d->partCount()&&zip.open(imported,&why);
            if(complete)for(const auto& entry:entries){
                const auto* item=zip.find(entry);QByteArray xml;
                if(!item||!zip.read(*item,&xml,&why,32LL*1024*1024)){complete=false;break;}
                QXmlStreamReader verify(xml);
                while(!verify.atEnd())verify.readNext();
                if(verify.hasError()){complete=false;break;}
                if(slideshow::nativeSlideTiming(xml).morphMs>0)++morphs;
            }
            if(morphs>0)d->addImportFeatureRisk({"pptx-morph","Morph gốc",
                "Engine có thể bỏ Morph khi xuất lại PPTX. Giữ nguyên tệp gốc; chỉ lưu bản sao sau khi xác nhận.",morphs,false,true});
            if(!complete)d->addImportFeatureRisk({"pptx-timing-unverified","Transition chưa xác minh",
                "Không kiểm tra đầy đủ dữ liệu Transition gốc. Không ghi đè tệp nguồn.",1,false,true});
        }
    }
    return d;
}

std::unique_ptr<dung::Document> EngineHost::createNew(dung::DocKind kind, QString* error) {
    if (!start()) { if (error) *error = m_error; return nullptr; }
    std::string err;
    auto d = m_engine->createNew(kind, &err);
    if (!d && error) *error = qs(err);
    return d;
}
