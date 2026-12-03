// SPDX-License-Identifier: MPL-2.0
#include "UpdateCore.h"

#include <QCryptographicHash>
#include <QObject>
#include <QFile>
#include <QSaveFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace update {

Version parseVersion(const QString& in) {
    Version v;
    QString s = in.trimmed();
    if (s.startsWith(QLatin1Char('v')) || s.startsWith(QLatin1Char('V'))) s = s.mid(1);
    const int plus = s.indexOf(QLatin1Char('+'));
    if (plus >= 0) {
        static const QRegularExpression buildRe(QStringLiteral("^[A-Za-z0-9-]+(?:\\.[A-Za-z0-9-]+)*$"));
        if (!buildRe.match(s.mid(plus+1)).hasMatch()) return v;
        s = s.left(plus);
    }
    QString pre;
    const int dash = s.indexOf(QLatin1Char('-'));
    if (dash >= 0) { pre = s.mid(dash + 1); s = s.left(dash); if (pre.isEmpty()) return v; }
    if (s.isEmpty()) return v;
    static const QRegularExpression numRe(QStringLiteral("^\\d{1,9}$"));
    for (const QString& part : s.split(QLatin1Char('.'))) {
        if (!numRe.match(part).hasMatch()) return v;
        v.nums.append(part.toInt());
    }
    if (v.nums.size() > 4) return v;
    if (!pre.isEmpty()) {
        static const QRegularExpression idRe(QStringLiteral("^[0-9A-Za-z]+$"));
        for (const QString& id : pre.split(QLatin1Char('.'))) {
            if (!idRe.match(id).hasMatch()) return v;
            v.pre.append(id);
        }
    }
    v.valid = true;
    return v;
}

static bool isNum(const QString& s) {
    for (QChar c : s) if (!c.isDigit()) return false;
    return !s.isEmpty();
}

int compare(const Version& a, const Version& b) {
    const int n = qMax(a.nums.size(), b.nums.size());
    for (int i = 0; i < n; ++i) {
        const int x = i < a.nums.size() ? a.nums[i] : 0;
        const int y = i < b.nums.size() ? b.nums[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    if (a.pre.isEmpty() && b.pre.isEmpty()) return 0;
    if (a.pre.isEmpty()) return 1;    // bản chính thức > bản thử nghiệm
    if (b.pre.isEmpty()) return -1;
    const int m = qMax(a.pre.size(), b.pre.size());
    for (int i = 0; i < m; ++i) {
        if (i >= a.pre.size()) return -1;  // ít trường hơn nhỏ hơn
        if (i >= b.pre.size()) return 1;
        const QString &x = a.pre[i], &y = b.pre[i];
        const bool xn = isNum(x), yn = isNum(y);
        if (xn && yn) {
            const qlonglong xi = x.toLongLong(), yi = y.toLongLong();
            if (xi != yi) return xi < yi ? -1 : 1;
        } else if (xn != yn) {
            return xn ? -1 : 1;  // số < chữ
        } else if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    return 0;
}

bool isNewer(const QString& current, const QString& candidate, QString* err) {
    const Version c = parseVersion(current), d = parseVersion(candidate);
    if (!c.valid || !d.valid) {
        if (err) *err = QObject::tr("Không đọc được số phiên bản (\"%1\" / \"%2\"), không kết luận có bản mới.").arg(current, candidate);
        return false;
    }
    return compare(d, c) > 0;
}

AttemptObservation observeUpdateAttempt(const QString& previous,const QString& target,const QString& running){
    const auto p=parseVersion(previous),t=parseVersion(target),r=parseVersion(running);
    if(!p.valid||!t.valid||!r.valid||compare(t,p)<0)return AttemptObservation::Invalid;
    const int relation=compare(r,t);
    if(relation<0)return AttemptObservation::OlderThanTarget;
    if(relation>0)return AttemptObservation::NewerThanTarget;
    return compare(t,p)==0?AttemptObservation::RepairUnconfirmed:AttemptObservation::TargetReached;
}

RecoveryDecision decideRecovery(const RecoveryFacts& f){
    using D=RecoveryDecision;
    // Never silently downgrade a same-version repair, a prerelease, or a
    // numerically equivalent but differently named recovery release.
    const auto previous=parseVersion(f.previous), target=parseVersion(f.target);
    if(!safeReleaseSegment(f.previous)||!safeReleaseSegment(f.target)||
       !previous.valid||!target.valid||!previous.pre.isEmpty()||!target.pre.isEmpty()||
       compare(previous,target)>=0)
        return D::NoAutomaticRecovery;
    if(f.install==InstallOutcome::Cancelled)return D::NoAutomaticRecovery;
    if(f.install==InstallOutcome::Pending)return D::Wait;
    if(f.install==InstallOutcome::Completed&&f.startup==StartupOutcome::Healthy)return D::Finished;
    if(f.install==InstallOutcome::Completed&&
       (f.startup==StartupOutcome::NotStarted||f.startup==StartupOutcome::Pending))
        return D::Wait;
    // A timeout or missing status is not proof of failure. Only an actual
    // failed installer or a definitively failed startup can trigger recovery.
    if(f.install!=InstallOutcome::Failed&&
       !(f.install==InstallOutcome::Completed&&f.startup==StartupOutcome::Failed))
        return D::NoAutomaticRecovery;
    if(!f.consent||!f.recoveryVerified||f.rollbackAlreadyAttempted||
       f.recoveryVersion!=f.previous||!f.allProcessesStopped)
        return D::NoAutomaticRecovery;
    return D::RestorePrevious;
}

bool isTrustedUrl(const QUrl& u) {
    if (!u.isValid() || u.scheme() != QLatin1String("https")) return false;
    if (!u.userInfo().isEmpty()) return false;
    const QString h = u.host().toLower();
    auto ends = [&](const QString& dom) { return h == dom || h.endsWith(QLatin1Char('.') + dom); };
    return ends(QStringLiteral("github.com")) || ends(QStringLiteral("githubusercontent.com"));
}

Release parseRelease(const QByteArray& json) {
    Release r;
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        r.error = QObject::tr("Phản hồi từ máy chủ không phải JSON hợp lệ.");
        return r;
    }
    const QJsonObject o = doc.object();
    r.tag = o.value(QStringLiteral("tag_name")).toString();
    if (r.tag.isEmpty()) { r.error = QObject::tr("Phản hồi thiếu số phiên bản (tag_name)."); return r; }
    const Version v = parseVersion(r.tag);
    if (!v.valid || !safeReleaseSegment(r.tag)) { r.error = QObject::tr("Số phiên bản \"%1\" không đúng định dạng.").arg(r.tag); return r; }
    r.version = r.tag.startsWith(QLatin1Char('v')) || r.tag.startsWith(QLatin1Char('V')) ? r.tag.mid(1) : r.tag;
    r.notes = o.value(QStringLiteral("body")).toString();
    r.pageUrl = o.value(QStringLiteral("html_url")).toString();
    r.prerelease = o.value(QStringLiteral("prerelease")).toBool();
    r.draft = o.value(QStringLiteral("draft")).toBool();
    for (const QJsonValue& av : o.value(QStringLiteral("assets")).toArray()) {
        const QJsonObject a = av.toObject();
        Asset as;
        as.name = a.value(QStringLiteral("name")).toString();
        as.url = a.value(QStringLiteral("browser_download_url")).toString();
        as.size = a.value(QStringLiteral("size")).toVariant().toLongLong();
        if (!safeAssetName(as.name)) {
            r.rejected << as.name;
            continue;
        }
        if (!isTrustedUrl(QUrl(as.url))) { r.rejected << as.name; continue; }
        r.assets.append(as);
    }
    r.ok = true;
    return r;
}

Asset findInstaller(const Release& r) {
    if(!r.ok||!safeReleaseSegment(r.version))return {};
    const auto expected=QStringLiteral("DungOffice-Setup-%1-x64.exe").arg(r.version);
    Asset found;
    for(const auto& a:r.assets){
        if(a.name.compare(expected,Qt::CaseInsensitive)!=0)continue;
        if(!found.name.isEmpty())return {}; // ambiguous asset identity
        found=a;
    }
    return found;
}

Asset findChecksumAsset(const Release& r, const QString& installerName) {
    for (const Asset& a : r.assets)
        if (a.name.compare(installerName + QStringLiteral(".sha256"), Qt::CaseInsensitive) == 0) return a;
    for (const Asset& a : r.assets) {
        const QString n = a.name.toLower();
        if (n == QLatin1String("sha256sums") || n == QLatin1String("sha256sums.txt")) return a;
    }
    return {};
}

bool matchesRecoveryRelease(const Release& r,const QString& installedVersion){
    if(!safeReleaseSegment(installedVersion)||!parseVersion(installedVersion).pre.isEmpty()||
       !r.ok||r.draft||r.prerelease||r.version!=installedVersion||
       r.tag!=QStringLiteral("v")+installedVersion)return false;
    const auto inst=findInstaller(r),sum=findChecksumAsset(r,inst.name);
    if(inst.name.isEmpty()||sum.name.isEmpty())return false;
    const QString root=QStringLiteral("https://github.com/dungmao2023-art/DUngoff/releases/download/")+r.tag+QLatin1Char('/');
    auto exact=[&](const Asset& asset){
        const QUrl actual(asset.url),expected(root+asset.name);
        return actual==expected&&actual.query().isEmpty()&&actual.fragment().isEmpty();
    };
    return exact(inst)&&exact(sum);
}

QMap<QString, QString> parseChecksums(const QString& text) {
    QMap<QString, QString> m;
    QStringList conflict;
    static const QRegularExpression re(QStringLiteral("^([0-9A-Fa-f]{64})\\s+\\*?(.+?)\\s*$"));
    for (const QString& raw : text.split(QRegularExpression(QStringLiteral("\\r?\\n")))) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        const auto mm = re.match(line);
        if (!mm.hasMatch()) continue;
        const QString name = mm.captured(2).toLower();
        const QString hex = mm.captured(1).toLower();
        if (m.contains(name) && m.value(name) != hex) conflict << name;
        m.insert(name, hex);
    }
    for (const QString& c : conflict) m.remove(c);
    return m;
}

QString expectedHash(const QString& checksumText, const QString& installerName, QString* err, bool allowBare) {
    const auto m = parseChecksums(checksumText);
    const QString key = installerName.toLower();
    if (m.contains(key)) return m.value(key);
    // Tệp .sha256 riêng của bộ cài có thể chỉ chứa đúng một mã không kèm tên.
    static const QRegularExpression bare(QStringLiteral("^\\s*([0-9A-Fa-f]{64})\\s*$"));
    const auto mm = bare.match(checksumText);
    if (allowBare && mm.hasMatch()) return mm.captured(1).toLower();
    if (err) *err = QObject::tr("Không có mã SHA-256 rõ ràng cho \"%1\" trong tệp checksum (thiếu hoặc mâu thuẫn).").arg(installerName);
    return {};
}

bool verifyFile(const QString& path, const QString& expectedHex, QString* err) {
    static const QRegularExpression hexRe(QStringLiteral("^[0-9a-f]{64}$"));
    const QString exp = expectedHex.trimmed().toLower();
    if (!hexRe.match(exp).hasMatch()) {
        if (err) *err = QObject::tr("Mã SHA-256 mong đợi không hợp lệ.");
        return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = QObject::tr("Không mở được tệp đã tải để kiểm tra.");
        return false;
    }
    QCryptographicHash h(QCryptographicHash::Sha256);
    if (!h.addData(&f)) {
        if (err) *err = QObject::tr("Không đọc hết tệp để tính SHA-256.");
        return false;
    }
    const QString got = QString::fromLatin1(h.result().toHex());
    if (got != exp) {
        if (err) *err = QObject::tr("SHA-256 KHÔNG khớp (nhận %1…, mong đợi %2…). Tệp bị loại bỏ.").arg(got.left(12), exp.left(12));
        return false;
    }
    return true;
}

bool safeReleaseSegment(const QString& name) {
    static const QRegularExpression re(QStringLiteral("^[vV]?[0-9][A-Za-z0-9.+-]{0,79}$"));
    return re.match(name).hasMatch()&&!name.endsWith(QLatin1Char('.'))&&parseVersion(name).valid;
}
bool safeAssetName(const QString& name) {
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,159}$"));
    static const QRegularExpression device(QStringLiteral("^(CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9])(?:\\.|$)"),QRegularExpression::CaseInsensitiveOption);
    return re.match(name).hasMatch()&&!name.contains(QStringLiteral(".."))&&!name.endsWith(QLatin1Char('.'))&&!device.match(name).hasMatch();
}
Asset findDesignPack(const Release& r) {
    for(const auto& a:r.assets)
        if(a.name==QStringLiteral("DungOffice-Templates-ppt-offline-design.zip"))return a;
    return {};
}
static bool safeLocalFile(const QFileInfo& file){
    return file.isFile()&&!file.isSymLink()&&!file.isJunction()&&
        QDir::cleanPath(file.canonicalFilePath()).compare(QDir::cleanPath(file.absoluteFilePath()),Qt::CaseInsensitive)==0;
}
static bool installerName(const QString& name){
    static const QRegularExpression setup(QStringLiteral("^DungOffice-Setup-[A-Za-z0-9.+-]+-x64\\.exe$"),QRegularExpression::CaseInsensitiveOption);
    return safeAssetName(name)&&setup.match(name).hasMatch();
}
bool saveInstallerReceipt(const QString& path,const QString& expectedHex,QString* error){
    const QFileInfo file(path),receipt(path+QStringLiteral(".sha256"));
    if(!installerName(file.fileName())||!safeLocalFile(file)||file.size()<=0||
       receipt.isSymLink()||receipt.isJunction()||(receipt.exists()&&!safeLocalFile(receipt))||
       !verifyFile(path,expectedHex,error))return false;
    QSaveFile out(receipt.absoluteFilePath());
    const QByteArray data=expectedHex.trimmed().toLower().toLatin1()+"  "+file.fileName().toUtf8()+"\n";
    if(!out.open(QIODevice::WriteOnly)||out.write(data)!=data.size()||!out.commit()){
        if(error)*error=QObject::tr("Không lưu được mã kiểm tra của bộ cài dự phòng.");
        return false;
    }
    return true;
}
bool verifyCachedInstaller(const QString& path,QString* expectedHex){
    if(expectedHex)expectedHex->clear();
    const QFileInfo file(path),receipt(path+QStringLiteral(".sha256"));
    if(!installerName(file.fileName())||!safeLocalFile(file)||file.size()<=0||file.size()>1024LL*1024*1024||
       !safeLocalFile(receipt)||receipt.size()<=0||receipt.size()>4096)return false;
    QFile sum(receipt.absoluteFilePath());
    if(!sum.open(QIODevice::ReadOnly))return false;
    const auto hashes=parseChecksums(QString::fromUtf8(sum.read(4097)));
    const auto hash=hashes.value(file.fileName().toLower());
    if(hash.isEmpty()||!verifyFile(path,hash,nullptr))return false;
    if(expectedHex)*expectedHex=hash;
    return true;
}
CachedRollback findCachedRollback(const QString& cacheRoot,const QString& currentVersion){
    CachedRollback best;
    if(cacheRoot.isEmpty()||!safeReleaseSegment(currentVersion))return best;
    const auto current=parseVersion(currentVersion);
    const QFileInfo top(cacheRoot);
    if(!top.isDir()||top.isSymLink()||top.isJunction()||
       QDir::cleanPath(top.canonicalFilePath()).compare(QDir::cleanPath(top.absoluteFilePath()),Qt::CaseInsensitive)!=0)return best;
    const auto dirs=QDir(top.absoluteFilePath()).entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks);
    for(const auto& dir:dirs){
        const auto name=dir.fileName();
        if(!safeReleaseSegment(name)||dir.isSymLink()||dir.isJunction()||
           QDir::cleanPath(dir.canonicalFilePath()).compare(QDir::cleanPath(dir.absoluteFilePath()),Qt::CaseInsensitive)!=0)continue;
        const auto version=parseVersion(name);
        if(compare(version,current)>=0||(!best.path.isEmpty()&&compare(version,parseVersion(best.version))<=0))continue;
        // A receipt for a different installer version in this directory
        // must not authorize downgrading to the claimed version.
        const auto normalized=name.startsWith(QLatin1Char('v'))||name.startsWith(QLatin1Char('V'))?name.mid(1):name;
        const auto expectedName=QStringLiteral("DungOffice-Setup-%1-x64.exe").arg(normalized);
        const auto files=QDir(dir.absoluteFilePath()).entryInfoList(QDir::Files|QDir::NoSymLinks);
        for(const auto& file:files){
            if(file.fileName().compare(expectedName,Qt::CaseInsensitive)!=0)continue;
            QString hash;
            if(verifyCachedInstaller(file.absoluteFilePath(),&hash)){
                best={name,file.absoluteFilePath(),hash};break;
            }
        }
    }
    return best;
}
int cleanDownloadCache(const QString& cacheRoot,const QString& keepVersion,QStringList* failures) {
    if(cacheRoot.isEmpty())return 0;
    const QFileInfo top(cacheRoot);
    // Never follow a symlink/junction or a path redirected outside its lexical location.
    if(!top.isDir()||top.isSymLink()||top.isJunction()||
       QDir::cleanPath(top.canonicalFilePath()).compare(QDir::cleanPath(top.absoluteFilePath()),Qt::CaseInsensitive)!=0)return 0;
    int removed=0;
    QDir root(top.absoluteFilePath());
    const auto current=parseVersion(keepVersion);
    // A corrupt/unknown installed version must never authorize deletion.
    if(!current.valid||!safeReleaseSegment(keepVersion))return 0;
    const auto dirs=root.entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks);
    const auto safeDirectory=[](const QFileInfo& dir){
        return safeReleaseSegment(dir.fileName())&&!dir.isSymLink()&&!dir.isJunction()&&
            QDir::cleanPath(dir.canonicalFilePath()).compare(QDir::cleanPath(dir.absoluteFilePath()),Qt::CaseInsensitive)==0;
    };
    QString previous, verifiedPrevious;
    for(const auto& dir:dirs){
        if(!safeDirectory(dir))continue;
        const auto version=parseVersion(dir.fileName());
        if(compare(version,current)>=0)continue;
        // Only a directory containing a plausible full installer is a rollback candidate.
        const QDir d(dir.absoluteFilePath());
        bool hasInstaller=false, verified=false;
        for(const auto& file:d.entryInfoList(QDir::Files|QDir::NoSymLinks)){
            if(safeLocalFile(file)&&file.size()>0&&installerName(file.fileName())){
                hasInstaller=true;
                const auto dirName=dir.fileName();
                const auto normalized=dirName.startsWith(QLatin1Char('v'))||dirName.startsWith(QLatin1Char('V'))?dirName.mid(1):dirName;
                if(file.fileName().compare(QStringLiteral("DungOffice-Setup-%1-x64.exe").arg(normalized),Qt::CaseInsensitive)==0&&
                   verifyCachedInstaller(file.absoluteFilePath())){verified=true;break;}
            }
        }
        if(verified&&(verifiedPrevious.isEmpty()||compare(version,parseVersion(verifiedPrevious))>0))verifiedPrevious=dir.fileName();
        if(!hasInstaller)continue;
        if(previous.isEmpty()||compare(version,parseVersion(previous))>0)previous=dir.fileName();
    }
    for(const auto& dir:dirs){
        if(!safeDirectory(dir)||dir.fileName()==previous||dir.fileName()==verifiedPrevious)continue;
        // Retain current aliases (v1.2.3, 1.2.3+build) and every newer
        // download, including an installer awaiting user approval.
        if(compare(parseVersion(dir.fileName()),current)>=0)continue;
        QDir version(dir.absoluteFilePath());
        for(const auto& file:version.entryInfoList(QDir::Files|QDir::NoSymLinks)){
            if(!safeAssetName(file.fileName())||file.isJunction()||
               (!installerName(file.fileName())&&file.fileName()!=QStringLiteral("DungOffice-Templates-ppt-offline-design.zip")))continue;
            if(QFile::remove(file.absoluteFilePath())){
                ++removed;
                const QFileInfo receipt(file.absoluteFilePath()+QStringLiteral(".sha256"));
                if(installerName(file.fileName())&&safeLocalFile(receipt)&&!QFile::remove(receipt.absoluteFilePath())&&failures)failures->append(receipt.fileName());
            }
            else if(failures)failures->append(file.fileName());
        }
        root.rmdir(dir.fileName()); // only removes an empty directory
    }
    return removed;
}

}  // namespace update
