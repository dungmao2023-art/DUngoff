// SPDX-License-Identifier: MPL-2.0
#include "PdfOps.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QBuffer>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QTransform>
#include <QPageLayout>
#include <QPageSize>
#include <QPdfWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QTemporaryDir>
#include <QPair>
#include <QProcess>
#include <QRandomGenerator>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryFile>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace dungpdf {

namespace {

QString tr(const char* s) { return QString::fromUtf8(s); }

struct Run {
    bool missing = false;  // không có qpdf
    int code = -1;         // mã thoát của qpdf; -1 = không chạy được/bị lỗi; -2 = quá giờ
    QString out;
    QString err;
};

Run runQpdf(const QStringList& args) {
    Run r;
    const QString prog = findQpdf();
    if (prog.isEmpty()) {
        r.missing = true;
        return r;
    }
    QProcess p;
    p.setProgram(prog);
    p.setArguments(args);
    p.start();
    if (!p.waitForStarted(15000)) {
        r.err = p.errorString();
        return r;
    }
    if (!p.waitForFinished(10 * 60 * 1000)) {
        p.kill();
        p.waitForFinished(3000);
        r.code = -2;
        r.err = tr("quá thời gian chờ");
        return r;
    }
    r.code = p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
    r.out = QString::fromUtf8(p.readAllStandardOutput());
    r.err = QString::fromUtf8(p.readAllStandardError());
    return r;
}

QString firstLine(const QString& s) {
    const QString t = s.trimmed();
    const int nl = t.indexOf(QLatin1Char('\n'));
    return nl < 0 ? t : t.left(nl).trimmed();
}

bool mentionsPassword(const QString& err) { return err.contains(QLatin1String("password"), Qt::CaseInsensitive); }

// Mật khẩu đưa cho qpdf bằng --password=. Đã thử --password-file và @tệp: qpdf 12.3.2 trên Windows không
// nhận được (thoát mã 2). Hạn chế: tiến trình cùng người dùng có thể thấy mật khẩu trên dòng lệnh trong lúc qpdf chạy.
class PasswordFile {
public:
    explicit PasswordFile(const QString& password) {
        if (!password.isEmpty()) m_args << QStringLiteral("--password=") + password;
    }
    // Khi chỉ đọc thông tin thì không thêm --decrypt (qpdf bản mới từ chối tuỳ chọn biến đổi đi kèm tuỳ chọn kiểm tra).
    QStringList args(bool decrypt = true) const {
        QStringList a = m_args;
        if (decrypt && !a.isEmpty()) a << QStringLiteral("--decrypt");
        return a;
    }

private:
    QStringList m_args;
};

bool looksLikePdf(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    if (f.read(5) != "%PDF-") return false;
    const qint64 size = f.size();
    f.seek(qMax<qint64>(0, size - 2048));
    return f.readAll().contains("%%EOF");
}

bool sameFile(const QString& a, const QString& b) {
    const QFileInfo fa(a), fb(b);
    if (fa.exists() && fb.exists()) {
        if (fa.canonicalFilePath() == fb.canonicalFilePath()) return true;
#ifdef Q_OS_WIN
        const auto identity=[](const QString& path,BY_HANDLE_FILE_INFORMATION& info) {
            HANDLE h=CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()).utf16()),
                0,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(h==INVALID_HANDLE_VALUE)return false;
            const bool ok=GetFileInformationByHandle(h,&info)!=0;CloseHandle(h);return ok;
        };
        BY_HANDLE_FILE_INFORMATION ia{},ib{};
        // Fail closed when an existing destination's identity cannot be established.
        if(!identity(a,ia)||!identity(b,ib))return true;
        return ia.dwVolumeSerialNumber==ib.dwVolumeSerialNumber &&
            ia.nFileIndexHigh==ib.nFileIndexHigh && ia.nFileIndexLow==ib.nFileIndexLow;
#else
        struct stat ia{},ib{};
        if(::stat(QFile::encodeName(a).constData(),&ia)!=0 || ::stat(QFile::encodeName(b).constData(),&ib)!=0)return true;
        return ia.st_dev==ib.st_dev && ia.st_ino==ib.st_ino;
#endif
    }
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    return QDir::cleanPath(fa.absoluteFilePath()).compare(QDir::cleanPath(fb.absoluteFilePath()), cs) == 0;
}

QString randomHex() { return QString::number(QRandomGenerator::global()->generate(), 16).rightJustified(8, QLatin1Char('0')); }

QString backupPathFor(const QString& path) {
    const QFileInfo fi(path);
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString base = fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral(".dung-backup-") + stamp;
    const QString ext = fi.suffix().isEmpty() ? QString() : QLatin1Char('.') + fi.suffix();
    QString cand = base + ext;
    for (int n = 1; QFileInfo::exists(cand); ++n) cand = base + QLatin1Char('-') + QString::number(n) + ext;
    return cand;
}

bool replaceFile(const QString& from, const QString& to) {
#ifdef Q_OS_WIN
    return MoveFileExW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(from).utf16()),
                       reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(to).utf16()),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    return std::rename(QFile::encodeName(from).constData(), QFile::encodeName(to).constData()) == 0;
#endif
}

// Publish only a complete file, without overwriting a competing destination.
// POSIX filesystems without hardlinks fail closed; Windows rename does not need a hardlink.
bool publishNew(const QString& from,const QString& to) {
#ifdef Q_OS_WIN
    return MoveFileExW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(from).utf16()),
        reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(to).utf16()),MOVEFILE_WRITE_THROUGH)!=0;
#else
    return ::link(QFile::encodeName(from).constData(),QFile::encodeName(to).constData())==0;
#endif
}

// Chuyển lỗi của qpdf thành thông báo tiếng Việt. Trả true nếu chạy được (mã 0 hoặc 3 = có cảnh báo).
bool judge(const Run& r, Result& res) {
    if (r.missing) {
        res.error = tr("Không tìm thấy qpdf (bộ công cụ PDF). Hãy cài lại Dũng Office.");
        return false;
    }
    if (r.code == 0) return true;
    if (r.code == 3) {
        res.warnings << tr("qpdf cảnh báo: ") + firstLine(r.err);
        return true;
    }
    if (r.code == -2) {
        res.error = tr("Thao tác PDF quá thời gian chờ và đã bị dừng.");
        return false;
    }
    if (mentionsPassword(r.err)) {
        res.needPassword = true;
        res.error = tr("Tệp được bảo vệ bằng mật khẩu. Nhập mật khẩu đúng để tiếp tục.");
        return false;
    }
    res.error = tr("Không xử lý được PDF (tệp có thể hỏng): ") + firstLine(r.err);
    return false;
}

// Gom danh sách chỉ số 0-based thành chuỗi trang kiểu qpdf: "1,3,5-7".
QString rangeFromIndexes(const QList<int>& idx) {
    QStringList parts;
    int i = 0;
    while (i < idx.size()) {
        int j = i;
        while (j + 1 < idx.size() && idx[j + 1] == idx[j] + 1) ++j;
        parts << (j > i ? QStringLiteral("%1-%2").arg(idx[i] + 1).arg(idx[j] + 1) : QString::number(idx[i] + 1));
        i = j + 1;
    }
    return parts.join(QLatin1Char(','));
}

// Full content fingerprint, not merely timestamp or file size.
QByteArray sourceSha256(const QString& path) {
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly))return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if(!hash.addData(&file))return {};
    return hash.result();
}

// Quy trình ghi an toàn dùng chung. `makeArgs(tmp)` dựng đối số qpdf ghi ra `tmp`.
// Optional confirmed fingerprint applies to the first source only.
template <class MakeArgs>
Result writeSafely(const QStringList& sources, const QString& destIn, bool allowReplace, MakeArgs makeArgs,
                   const QByteArray& expectedSource = {}, int expectedPages = 0) {
    Result res;
    auto sourceUnchanged=[&]{
        return expectedSource.isEmpty()||(!sources.isEmpty()&&sourceSha256(sources.first())==expectedSource);
    };
    if(!sourceUnchanged()){res.error=tr("Tệp nguồn đã thay đổi. Hãy kiểm tra lại.");return res;}
    const QString dest = QFileInfo(destIn).absoluteFilePath();
    const QFileInfo di(dest);
    if (!QDir(di.absolutePath()).exists()) {
        res.error = tr("Thư mục đích không tồn tại: ") + QDir::toNativeSeparators(di.absolutePath());
        return res;
    }
    for (const QString& s : sources) {
        if (sameFile(s, dest)) {
            res.error = tr("Không được lưu đè lên tệp gốc. Hãy chọn một tên khác.");
            return res;
        }
    }
    const bool exists = di.exists();
    if (di.isSymLink() || (exists && !di.isFile())) {
        res.error=tr("Không ghi vào liên kết hoặc đích không phải tệp thường."); return res;
    }
    if (exists && !allowReplace) {
        res.error = tr("Tệp đích đã tồn tại. Chọn tên khác hoặc xác nhận thay thế.");
        return res;
    }

    const qint64 oldSize=exists?di.size():-1;
    const QDateTime oldModified=exists?di.lastModified():QDateTime();
    QTemporaryDir work(QDir(di.absolutePath()).filePath(QStringLiteral("~dung-pdf-XXXXXX")));
    if(!work.isValid()){res.error=tr("Không tạo được thư mục tạm.");return res;}
    const QString tmp=work.filePath(QStringLiteral("result.pdf"));

    if (!judge(runQpdf(makeArgs(tmp)), res)) return res;
    if (!looksLikePdf(tmp)) {
        res.error = tr("Tệp tạm ghi ra không hợp lệ, đã hủy. Tệp gốc không thay đổi.");
        return res;
    }
    const Run check = runQpdf({QStringLiteral("--check"), tmp});
    if (check.code != 0 && check.code != 3) {
        res.error = tr("Kết quả không qua bước kiểm tra, đã hủy. Tệp gốc không thay đổi.");
        return res;
    }
    if(expectedPages>0){const auto verified=dungpdf::info(tmp);if(!verified.ok||verified.pages!=expectedPages){res.error=tr("Số trang đầu ra không đúng; chưa công bố kết quả.");return res;}}
    if(!sourceUnchanged()){res.error=tr("Tệp nguồn đã thay đổi trong lúc xử lý. Chưa công bố kết quả.");return res;}
    if (exists) {
        auto unchanged=[&] {
            const QFileInfo current(dest);
            if(!current.isFile()||current.isSymLink()||current.size()!=oldSize||current.lastModified()!=oldModified)return false;
            for(const auto& source:sources)if(sameFile(source,dest))return false;
            return true;
        };
        if(!unchanged()){res.error=tr("Tệp đích thay đổi trong lúc xử lý; không thay thế.");return res;}
        const QString backup=backupPathFor(dest);
        const QString stagedBackup=work.filePath(QStringLiteral("backup.tmp"));
        if (!QFile::copy(dest, stagedBackup) || !unchanged() || !publishNew(stagedBackup,backup)) {
            res.error = tr("Không sao lưu được tệp cũ an toàn nên chưa thay thế. Tệp cũ giữ nguyên.");
            return res;
        }
        res.backup = backup;
        if(!unchanged()){res.error=tr("Tệp đích thay đổi sau sao lưu; không thay thế.");return res;}
    }
    if(!sourceUnchanged()){res.error=tr("Tệp nguồn đã thay đổi trước khi công bố kết quả.");return res;}
    if (!(exists ? replaceFile(tmp, dest) : publishNew(tmp,dest))) {
        res.error = tr("Không ghi được tệp đích (đang mở ở chương trình khác hoặc không đủ quyền).");
        return res;
    }
    res.ok = true;
    res.files << dest;
    return res;
}

}  // namespace

QString findQpdf() {
    const QString env = qEnvironmentVariable("DUNG_QPDF");
    if (!env.isEmpty() && QFileInfo::exists(env)) return env;
#ifdef Q_OS_WIN
    const QString exe = QStringLiteral("qpdf.exe");
#else
    const QString exe = QStringLiteral("qpdf");
#endif
    if (QCoreApplication::instance()) {
        const QString local = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("qpdf/") + exe);
        if (QFileInfo::exists(local)) return local;
    }
    return QStandardPaths::findExecutable(QStringLiteral("qpdf"));
}

QList<int> parsePages(const QString& spec, int total, QString* error) {
    auto fail = [&](const QString& msg) {
        if (error) *error = msg;
        return QList<int>();
    };
    QList<int> out;
    if(error)error->clear();
    if(total<1 || spec.trimmed().isEmpty())return fail(tr("Chưa chọn trang nào."));
    const QStringList parts=spec.split(QLatin1Char(','));
    static const QRegularExpression syntax(QStringLiteral("\\A(?:[0-9]+\\s*-\\s*[0-9]*|-\\s*[0-9]+|[0-9]+)\\z"));
    for (const QString& raw : parts) {
        QString part=raw.trimmed();
        if(!syntax.match(part).hasMatch())return fail(tr("Khoảng trang không hợp lệ: ")+part);
        part.remove(QRegularExpression(QStringLiteral("\\s+")));
        int start = 0, end = 0;
        bool ok1 = true, ok2 = true;
        const int dash = part.indexOf(QLatin1Char('-'));
        if (dash >= 0) {
            const QString a = part.left(dash), b = part.mid(dash + 1);
            start = a.isEmpty() ? 1 : a.toInt(&ok1);
            end = b.isEmpty() ? total : b.toInt(&ok2);
        } else {
            start = end = part.toInt(&ok1);
        }
        if (!ok1 || !ok2) return fail(tr("Khoảng trang không hợp lệ: ") + part);
        if (start < 1 || end > total || start > end)
            return fail(tr("Khoảng trang không hợp lệ: ") + part + tr(" (tài liệu có %1 trang)").arg(total));
        if(qint64(out.size())+qint64(end)-start+1>1000000)
            return fail(tr("Chọn tối đa một triệu trang (kể cả trang lặp)."));
        for (qint64 i=start;i<=end;++i)out<<int(i-1);
    }
    if (out.isEmpty()) return fail(tr("Chưa chọn trang nào."));
    return out;
}

Info info(const QString& path, const QString& password) {
    Info inf;
    const QFileInfo fi(path);
    if (!fi.exists()) {
        inf.error = tr("Không tìm thấy tệp: ") + QDir::toNativeSeparators(path);
        return inf;
    }
    inf.bytes = fi.size();
    PasswordFile pw(password);
    QStringList args = pw.args(false);
    args << QStringLiteral("--show-npages") << path;
    Result tmp;
    const Run r = runQpdf(args);
    if (!judge(r, tmp)) {
        inf.error = tmp.error;
        inf.needPassword = tmp.needPassword;
        return inf;
    }
    if (!tmp.warnings.isEmpty()) inf.warning = tmp.warnings.first();
    bool countOk=false;
    inf.pages=r.out.trimmed().toInt(&countOk);
    if(!countOk||inf.pages<=0){inf.error=tr("Không đọc được số trang của PDF.");return inf;}
    QStringList enc=pw.args(false);
    enc<<QStringLiteral("--is-encrypted")<<path;
    const Run encryption=runQpdf(enc);
    // qpdf documents 0 = encrypted, 2 = not encrypted for this specific
    // inspection command. A process failure or diagnostics must not silently
    // bypass the user's encryption warning.
    if(encryption.missing||(encryption.code!=0&&encryption.code!=2)||
       !encryption.err.trimmed().isEmpty()||!encryption.out.trimmed().isEmpty()){
        inf.error=tr("Không xác minh được trạng thái mã hóa của PDF; chưa cho phép xuất bản sao.");
        return inf;
    }
    inf.encrypted=encryption.code==0;
    inf.ok=true;
    return inf;
}

Result merge(const QList<Input>& inputs, const QString& dest, bool allowReplace) {
    if (inputs.size() < 2) {
        Result r;
        r.error = tr("Cần ít nhất hai tệp để gộp.");
        return r;
    }
    QStringList sources;
    bool anyPassword = false;
    for (const Input& in : inputs) {
        sources << in.path;
        anyPassword = anyPassword || !in.password.isEmpty();
    }
    Result res = writeSafely(sources, dest, allowReplace, [&](const QString& tmp) {
        QStringList a{QStringLiteral("--empty")};
        if (anyPassword) a << QStringLiteral("--decrypt");
        a << QStringLiteral("--pages");
        for (const Input& in : inputs) {
            a << in.path;
            if (!in.password.isEmpty()) a << QStringLiteral("--password=") + in.password;
        }
        a << QStringLiteral("--") << tmp;
        return a;
    });
    if (res.ok && anyPassword) res.warnings << tr("Kết quả không còn mật khẩu.");
    return res;
}

QByteArray fingerprint(const QString& path){return sourceSha256(path);}
Result replacePageRange(const Input& source,int first,const QList<Input>& replacements,
                        const QByteArray& expectedSource,const QString& dest){
    Result r;
    if(expectedSource.size()!=32||fingerprint(source.path)!=expectedSource){r.error=tr("PDF nguồn đã thay đổi.");return r;}
    const auto original=info(source.path,source.password);
    if(!original.ok||original.encrypted||!source.password.isEmpty()){r.error=tr("Chỉ hỗ trợ tài liệu không mã hóa.");return r;}
    if(first<1||first>original.pages||replacements.isEmpty()||replacements.size()>20||
        replacements.size()>original.pages-first+1){r.error=tr("Khoảng trang thay thế không hợp lệ.");return r;}
    QStringList sources{source.path};
    for(const auto& item:replacements){
        const auto replacement=info(item.path);
        if(!item.password.isEmpty()||!replacement.ok||replacement.encrypted||replacement.pages!=1){
            r.error=tr("Mỗi trang OCR phải là một PDF không mã hóa có đúng một trang.");return r;}
        sources<<item.path;
    }
    const int last=first+int(replacements.size())-1;
    r=writeSafely(sources,dest,false,[&](const QString& tmp){
        QStringList a{QStringLiteral("--empty"),QStringLiteral("--pages")};
        if(first>1)a<<source.path<<QStringLiteral("1-%1").arg(first-1);
        for(const auto& item:replacements)a<<item.path<<QStringLiteral("1");
        if(last<original.pages)a<<source.path<<QStringLiteral("%1-%2").arg(last+1).arg(original.pages);
        a<<QStringLiteral("--")<<tmp;return a;
    },expectedSource,original.pages);
    if(r.ok)r.warnings<<tr("Giữ thứ tự và nội dung các trang khác; cấu trúc tài liệu, liên kết, biểu mẫu hoặc chữ ký có thể mất.");
    return r;
}
Result extract(const Input& in, const QString& pagesSpec, const QString& dest, bool allowReplace,const QByteArray& expectedSource) {
    Result res;
    const Info inf = info(in.path, in.password);
    if (!inf.ok) {
        res.error = inf.error;
        res.needPassword = inf.needPassword;
        return res;
    }
    QString perr;
    const QList<int> idx = parsePages(pagesSpec, inf.pages, &perr);
    if (idx.isEmpty()) {
        res.error = perr;
        return res;
    }
    PasswordFile pw(in.password);
    res = writeSafely({in.path}, dest, allowReplace, [&](const QString& tmp) {
        QStringList a = pw.args(false);
        // An owner-password-only PDF opens with an empty user password but
        // is still encrypted. After the UI confirms an unprotected export,
        // request decryption explicitly instead of inferring it from input.
        if (inf.encrypted) a << QStringLiteral("--decrypt");
        a << in.path << QStringLiteral("--pages") << QStringLiteral(".") << rangeFromIndexes(idx) << QStringLiteral("--") << tmp;
        return a;
    },expectedSource);
    if (res.ok && inf.encrypted) res.warnings << tr("Kết quả không còn mật khẩu.");
    return res;
}

Result organizePages(const Input& in,const QList<int>& pages,int expectedPages,
                     const QByteArray& expectedSource,const QString& dest){
    Result r;
    if(expectedSource.size()!=32||sourceSha256(in.path)!=expectedSource){
        r.error=tr("Nguồn đã thay đổi hoặc chưa được xác minh. Hãy mở lại trình quản lý trang.");return r;
    }
    const auto inf=info(in.path,in.password);
    if(!inf.ok){r.error=inf.error;r.needPassword=inf.needPassword;return r;}
    if(inf.pages!=expectedPages||expectedPages<1||expectedPages>200||pages.isEmpty()||pages.size()>expectedPages){
        r.error=tr("Danh sách trang không hợp lệ hoặc nguồn đã thay đổi.");return r;
    }
    QSet<int> seen;QList<int> indexes;
    for(int page:pages){
        if(page<1||page>expectedPages||seen.contains(page)){
            r.error=tr("Trang bị trùng hoặc nằm ngoài tài liệu.");return r;
        }
        seen.insert(page);indexes.append(page-1);
    }
    r=extract(in,rangeFromIndexes(indexes),dest,false,expectedSource);
    if(r.ok&&pages.size()<expectedPages)r.warnings<<tr("Đã bỏ %1 trang. Đây không phải công cụ xóa thông tin mật (redaction).").arg(expectedPages-pages.size());
    return r;
}
Result reorder(const Input& in, const QString& pagesSpec, const QString& dest, bool allowReplace,
               const QByteArray& expectedSource) {
    Result res;
    const auto identity=expectedSource.isEmpty()?sourceSha256(in.path):expectedSource;
    if(identity.size()!=32||sourceSha256(in.path)!=identity){
        res.error=tr("PDF nguồn đã thay đổi. Hãy chọn lại danh sách trang.");return res;
    }
    const auto inf = info(in.path, in.password);
    if (!inf.ok) { res.error = inf.error; res.needPassword = inf.needPassword; return res; }
    QString error;
    const auto indexes = parsePages(pagesSpec, inf.pages, &error);
    const QSet<int> unique(indexes.begin(), indexes.end());
    if (indexes.size() != inf.pages || unique.size() != inf.pages) {
        res.error = error.isEmpty() ? tr("Thứ tự phải chứa đủ mọi trang, mỗi trang đúng một lần.") : error;
        return res;
    }
    return extract(in, pagesSpec, dest, allowReplace,identity);
}

RemovePlan planRemovePages(const QString& pagesSpec,int total){
    RemovePlan plan;
    if(total<1||total>1000000){plan.error=tr("Số trang không hỗ trợ (tối đa một triệu).");return plan;}
    const auto selected=parsePages(pagesSpec,total,&plan.error);
    if(selected.isEmpty())return plan;
    const QSet<int> excluded(selected.begin(),selected.end());
    if(excluded.size()==total){plan.error=tr("Phải giữ lại ít nhất một trang.");return plan;}
    QList<int> keep;
    keep.reserve(total-excluded.size());
    for(int page=0;page<total;++page)if(!excluded.contains(page))keep.append(page);
    plan.removed=int(excluded.size());plan.retained=int(keep.size());plan.keepSpec=rangeFromIndexes(keep);
    plan.ok=true;return plan;
}
Result removePages(const Input& in,const QString& pagesSpec,int expectedPages,const QString& dest,
                   const QByteArray& expectedSource){
    Result r;
    if(expectedSource.size()!=32||sourceSha256(in.path)!=expectedSource){
        r.error=tr("PDF nguồn đã thay đổi hoặc chưa xác minh. Hãy chọn lại danh sách trang.");return r;
    }
    const auto inf=info(in.path,in.password);
    if(!inf.ok){r.error=inf.error;r.needPassword=inf.needPassword;return r;}
    if(inf.pages!=expectedPages){r.error=tr("Số trang nguồn đã thay đổi. Hãy chọn lại danh sách.");return r;}
    const auto plan=planRemovePages(pagesSpec,inf.pages);
    if(!plan.ok){r.error=plan.error;return r;}
    r=extract(in,plan.keepSpec,dest,false,expectedSource);
    if(r.ok)r.warnings<<tr("Đã loại %1 trang, giữ %2 trang theo thứ tự gốc. Đây không phải công cụ xóa thông tin mật (redaction).").arg(plan.removed).arg(plan.retained);
    return r;
}

Result splitEach(const Input& in, const QString& outDir) {
    Result res;
    const Info inf = info(in.path, in.password);
    if (!inf.ok) {
        res.error = inf.error;
        res.needPassword = inf.needPassword;
        return res;
    }
    const QDir dir(outDir);
    if (!dir.exists()) {
        res.error = tr("Thư mục đích không tồn tại: ") + QDir::toNativeSeparators(outDir);
        return res;
    }
    const QString stem = QFileInfo(in.path).completeBaseName();
    const int width = qMax(3, QString::number(inf.pages).size());
    QStringList finals;
    for (int i = 1; i <= inf.pages; ++i) {
        const QString name = QStringLiteral("%1-trang%2.pdf").arg(stem, QString::number(i).rightJustified(width, QLatin1Char('0')));
        const QString full = dir.filePath(name);
        if (QFileInfo::exists(full) || QFileInfo(full).isSymLink()) {
            res.error = tr("Đã có tệp trùng tên, không ghi đè: ") + name + tr(". Chọn thư mục khác.");
            return res;
        }
        finals << full;
    }

    const QString tmpName = QStringLiteral("~dung-split-") + randomHex();
    if (!dir.mkdir(tmpName)) {
        res.error = tr("Không tạo được thư mục tạm trong thư mục đích.");
        return res;
    }
    const QString tmpDir = dir.filePath(tmpName);
    struct Cleanup {
        QString path;
        ~Cleanup() { QDir(path).removeRecursively(); }
    } cleanup{tmpDir};

    PasswordFile pw(in.password);
    QStringList args = pw.args();
    args << in.path << QStringLiteral("--split-pages=1") << QDir(tmpDir).filePath(QStringLiteral("p.pdf"));
    if (!judge(runQpdf(args), res)) return res;

    QList<QPair<int, QString>> produced;
    static const QRegularExpression re(QStringLiteral("^p-(\\d+)\\.pdf$"));
    for (const QString& f : QDir(tmpDir).entryList({QStringLiteral("p-*.pdf")}, QDir::Files)) {
        const auto m = re.match(f);
        if (m.hasMatch()) produced << qMakePair(m.captured(1).toInt(), QDir(tmpDir).filePath(f));
    }
    std::sort(produced.begin(), produced.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (produced.size() != inf.pages) {
        res.error = tr("Số trang tách ra (%1) không khớp số trang gốc (%2), đã hủy.").arg(produced.size()).arg(inf.pages);
        return res;
    }
    for (const auto& p : produced) {
        if (!looksLikePdf(p.second)) {
            res.error = tr("Một trang tách ra không hợp lệ, đã hủy. Tệp gốc không thay đổi.");
            return res;
        }
    }
    QStringList moved;
    for (int i = 0; i < produced.size(); ++i) {
        if (!publishNew(produced[i].second, finals[i])) {
            // Do not remove already published names: another process may now own them.
            res.files=moved;
            res.error=tr("Không ghi được tệp: ")+QFileInfo(finals[i]).fileName()
                +tr(". Đã xuất %1 trang trước lỗi; không xóa các tệp đã xuất.").arg(moved.size());
            return res;
        }
        moved << finals[i];
    }
    res.ok = true;
    res.files = finals;
    if (!in.password.isEmpty()) res.warnings << tr("Kết quả không còn mật khẩu.");
    return res;
}

Result rotate(const Input& in, const QString& pagesSpec, int degrees, const QString& dest, bool allowReplace) {
    Result res;
    if (degrees % 90 != 0) {
        res.error = tr("Chỉ xoay theo bội số của 90 độ.");
        return res;
    }
    const int deg = ((degrees % 360) + 360) % 360;
    if (deg == 0) {
        res.error = tr("Góc xoay bằng 0 độ, không có gì để làm.");
        return res;
    }
    const Info inf = info(in.path, in.password);
    if (!inf.ok) {
        res.error = inf.error;
        res.needPassword = inf.needPassword;
        return res;
    }
    QString perr;
    // The rotate UI explicitly promises blank = all pages. Keep the
    // general parser strict for extraction/deletion where blank is unsafe.
    const auto selected=parsePages(pagesSpec.trimmed().isEmpty()?QStringLiteral("1-"):pagesSpec,inf.pages,&perr);
    if (selected.isEmpty()) {
        res.error = perr;
        return res;
    }
    QList<int> idx;
    QSet<int> seen;
    for(int page:selected)if(!seen.contains(page)){seen.insert(page);idx<<page;}
    PasswordFile pw(in.password);
    res = writeSafely({in.path}, dest, allowReplace, [&](const QString& tmp) {
        QStringList a = pw.args();
        a << QStringLiteral("--rotate=+%1:%2").arg(deg).arg(rangeFromIndexes(idx)) << in.path << tmp;
        return a;
    });
    if (res.ok && !in.password.isEmpty()) res.warnings << tr("Kết quả không còn mật khẩu.");
    return res;
}

Result compress(const Input& in, const QString& dest, bool allowReplace) {
    Result res;
    const Info inf = info(in.path, in.password);
    if (!inf.ok) {
        res.error = inf.error;
        res.needPassword = inf.needPassword;
        return res;
    }
    PasswordFile pw(in.password);
    res = writeSafely({in.path}, dest, allowReplace, [&](const QString& tmp) {
        QStringList a = pw.args();
        // Không nén lại ảnh: không mất chất lượng.
        a << QStringLiteral("--object-streams=generate") << QStringLiteral("--compress-streams=y")
          << QStringLiteral("--recompress-flate") << QStringLiteral("--compression-level=9") << in.path << tmp;
        return a;
    });
    if (res.ok) {
        if (QFileInfo(res.files.first()).size() >= inf.bytes)
            res.warnings << tr("Bản nén không nhỏ hơn bản gốc: tài liệu đã gọn hoặc chủ yếu là ảnh.");
        if (!in.password.isEmpty()) res.warnings << tr("Kết quả không còn mật khẩu.");
    }
    return res;
}

// ======================================================================================
// Đánh số trang, đóng dấu, ảnh -> PDF, trang trắng
// ======================================================================================
namespace {

QByteArray num(double v) { return QByteArray::number(v, 'f', 3); }
QByteArray num(qint64 v) { return QByteArray::number(v); }

// Bộ dựng PDF tối giản (bảng xref đúng). Đối tượng đánh số từ 1.
class Builder {
public:
    int reserve() { m_b.append(QByteArray()); return m_b.size(); }
    void set(int id, const QByteArray& body) { m_b[id - 1] = body; }
    int add(const QByteArray& body) { m_b.append(body); return m_b.size(); }
    qint64 bytes() const { qint64 n = 0; for (const QByteArray& b : m_b) n += b.size(); return n; }
    QByteArray finish(int root) const {
        QByteArray out = "%PDF-1.5\n%\xE2\xE3\xCF\xD3\n";
        QList<qint64> offs;
        for (int i = 0; i < m_b.size(); ++i) {
            offs << out.size();
            out += QByteArray::number(i + 1) + " 0 obj\n" + m_b[i] + "\nendobj\n";
        }
        const qint64 x = out.size();
        out += "xref\n0 " + QByteArray::number(m_b.size() + 1) + "\n0000000000 65535 f \n";
        for (qint64 o : offs) {
            char line[40];
            std::snprintf(line, sizeof line, "%010lld 00000 n \n", static_cast<long long>(o));
            out += line;
        }
        out += "trailer\n<< /Size " + QByteArray::number(m_b.size() + 1) + " /Root " + QByteArray::number(root) +
               " 0 R >>\nstartxref\n" + QByteArray::number(x) + "\n%%EOF\n";
        return out;
    }

private:
    QList<QByteArray> m_b;
};

QByteArray streamObj(const QByteArray& dictExtra, const QByteArray& data) {
    return "<< " + dictExtra + " /Length " + QByteArray::number(data.size()) + " >>\nstream\n" + data + "\nendstream";
}

// Độ rộng ký tự Helvetica (1/1000 em) cho ASCII 32..126.
const int kHelv[95] = {
    278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278,  // 32..47
    556, 556, 556, 556, 556, 556, 556, 556, 556, 556, 278, 278, 584, 584, 584, 556,  // 48..63
    1015, 667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833, 722, 778, // 64..79
    667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 278, 278, 278, 469, 556,  // 80..95
    333, 556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500, 222, 833, 556, 556,  // 96..111
    556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584};      // 112..126

double textWidth(const QByteArray& t, double fs) {
    double w = 0;
    for (char ch : t) w += kHelv[static_cast<unsigned char>(ch) - 32];
    return w * fs / 1000.0;
}

bool isPrintableAscii(const QString& s) {
    for (QChar c : s)
        if (c.unicode() < 32 || c.unicode() > 126) return false;
    return true;
}

QByteArray pdfString(const QByteArray& t) {
    QByteArray o = "(";
    for (char ch : t) {
        if (ch == '(' || ch == ')' || ch == '\\') o += '\\';
        o += ch;
    }
    return o + ")";
}

// ---- ảnh
struct ImageObj {
    int w = 0, h = 0, comps = 0;
    QByteArray filter;  // "/DCTDecode" hoặc "/FlateDecode"
    QByteArray data;
    QByteArray alpha;   // luồng Flate của kênh alpha (xám 8 bit) nếu có
    int orient = 1;     // EXIF
};

int exifOrientation(const uchar* t, int len) {
    if (len < 16) return 1;
    const bool le = t[0] == 'I' && t[1] == 'I';
    if (!le && !(t[0] == 'M' && t[1] == 'M')) return 1;
    auto u16 = [&](int o) { return le ? (t[o] | (t[o + 1] << 8)) : ((t[o] << 8) | t[o + 1]); };
    auto u32 = [&](int o) {
        return le ? (quint32(t[o]) | quint32(t[o + 1]) << 8 | quint32(t[o + 2]) << 16 | quint32(t[o + 3]) << 24)
                  : (quint32(t[o]) << 24 | quint32(t[o + 1]) << 16 | quint32(t[o + 2]) << 8 | quint32(t[o + 3]));
    };
    const quint32 ifd = u32(4);
    if (ifd + 2 > quint32(len)) return 1;
    const int n = u16(int(ifd));
    for (int i = 0; i < n; ++i) {
        const quint32 e = ifd + 2 + quint32(i) * 12;
        if (e + 12 > quint32(len)) break;
        if (u16(int(e)) == 0x0112) {
            const int v = u16(int(e) + 8);
            return (v >= 1 && v <= 8) ? v : 1;
        }
    }
    return 1;
}

bool loadImage(const QString& path, ImageObj* im, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *err = tr("Không mở được ảnh: ") + QDir::toNativeSeparators(path);
        return false;
    }
    if (f.size() > 300LL * 1024 * 1024) {
        *err = tr("Ảnh quá lớn (trên 300 MB): ") + QFileInfo(path).fileName();
        return false;
    }
    const QByteArray d = f.readAll();
    const QString name = QFileInfo(path).fileName();
    const uchar* p = reinterpret_cast<const uchar*>(d.constData());
    const int n = d.size();
    if (n >= 4 && p[0] == 0xFF && p[1] == 0xD8) {  // JPEG: nhúng nguyên bản
        int i = 2, sof = -1, prec = 0;
        while (i + 4 <= n) {
            if (p[i] != 0xFF) { ++i; continue; }
            const int m = p[i + 1];
            if (m == 0xFF) { ++i; continue; }
            if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { i += 2; continue; }
            if (m == 0xD9 || m == 0xDA) break;
            const int len = (p[i + 2] << 8) | p[i + 3];
            if (len < 2 || i + 2 + len > n) break;
            if (m == 0xE1 && len >= 16 && std::memcmp(p + i + 4, "Exif\0\0", 6) == 0) im->orient = exifOrientation(p + i + 10, len - 8);
            if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
                sof = m;
                prec = p[i + 4];
                im->h = (p[i + 5] << 8) | p[i + 6];
                im->w = (p[i + 7] << 8) | p[i + 8];
                im->comps = p[i + 9];
                break;
            }
            i += 2 + len;
        }
        if (sof < 0 || im->w <= 0 || im->h <= 0) {
            *err = tr("Không đọc được kích thước ảnh JPEG (tệp hỏng?): ") + name;
            return false;
        }
        if (sof > 0xC2 || prec != 8 || (im->comps != 1 && im->comps != 3)) {
            *err = tr("Kiểu JPEG này chưa được hỗ trợ (CMYK, mã hóa số học hoặc không phải 8 bit): ") + name;
            return false;
        }
        im->filter = "/DCTDecode";
        im->data = d;
        return true;
    }
    if (n >= 8 && std::memcmp(p, "\x89PNG\r\n\x1a\n", 8) == 0) {
        QImage img;
        if (!img.loadFromData(d) || img.isNull()) {
            *err = tr("Không đọc được ảnh PNG (tệp hỏng?): ") + name;
            return false;
        }
        if (qint64(img.width()) * img.height() > 120LL * 1000 * 1000) {
            *err = tr("Ảnh quá lớn (trên 120 triệu điểm ảnh): ") + name;
            return false;
        }
        const bool alpha = img.hasAlphaChannel();
        const QImage c = img.convertToFormat(alpha ? QImage::Format_ARGB32 : QImage::Format_RGB888);
        const int w = c.width(), h = c.height();
        QByteArray rgb(w * h * 3, 0), a;
        if (alpha) a.resize(w * h);
        for (int y = 0; y < h; ++y) {
            if (alpha) {
                const QRgb* s = reinterpret_cast<const QRgb*>(c.constScanLine(y));
                for (int x = 0; x < w; ++x) {
                    rgb[(y * w + x) * 3 + 0] = char(qRed(s[x]));
                    rgb[(y * w + x) * 3 + 1] = char(qGreen(s[x]));
                    rgb[(y * w + x) * 3 + 2] = char(qBlue(s[x]));
                    a[y * w + x] = char(qAlpha(s[x]));
                }
            } else {
                std::memcpy(rgb.data() + qsizetype(y) * w * 3, c.constScanLine(y), size_t(w) * 3);
            }
        }
        im->w = w;
        im->h = h;
        im->comps = 3;
        im->filter = "/FlateDecode";
        im->data = qCompress(rgb, 6).mid(4);  // bỏ 4 byte độ dài của qCompress, còn lại là luồng zlib
        if (alpha) im->alpha = qCompress(a, 6).mid(4);
        return true;
    }
    *err = tr("Chỉ nhận ảnh JPEG hoặc PNG (đã kiểm tra theo nội dung tệp): ") + name;
    return false;
}

// Thêm đối tượng ảnh (và SMask nếu có) vào bộ dựng; trả id đối tượng ảnh.
int addImageObject(Builder& b, const ImageObj& im) {
    QByteArray extra;
    if (!im.alpha.isEmpty()) {
        const int sm = b.add(streamObj("/Type /XObject /Subtype /Image /Width " + QByteArray::number(im.w) + " /Height " +
                                           QByteArray::number(im.h) + " /ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode",
                                       im.alpha));
        extra = " /SMask " + QByteArray::number(sm) + " 0 R";
    }
    return b.add(streamObj("/Type /XObject /Subtype /Image /Width " + QByteArray::number(im.w) + " /Height " + QByteArray::number(im.h) +
                               " /ColorSpace " + QByteArray(im.comps == 1 ? "/DeviceGray" : "/DeviceRGB") + " /BitsPerComponent 8 /Filter " + im.filter + extra,
                           im.data));
}

// ---- hình học trang (qua qpdf --json)
struct PageGeom {
    double w = 612, h = 792;  // kích thước nhìn thấy (đã tính xoay)
    bool defaulted = false;
};

QJsonObject dictOf(const QJsonObject& objs, const QString& ref) {
    const QJsonObject o = objs.value(QStringLiteral("obj:") + ref).toObject();
    if (o.contains(QStringLiteral("value"))) return o.value(QStringLiteral("value")).toObject();
    return o.value(QStringLiteral("stream")).toObject().value(QStringLiteral("dict")).toObject();
}

QJsonValue inheritedKey(const QJsonObject& objs, QJsonObject dict, const QString& key) {
    for (int depth = 0; depth < 64; ++depth) {
        if (dict.contains(key)) return dict.value(key);
        const QString parent = dict.value(QStringLiteral("/Parent")).toString();
        if (parent.isEmpty()) break;
        dict = dictOf(objs, parent);
    }
    return QJsonValue();
}

QJsonValue resolveRef(const QJsonObject& objs, const QJsonValue& v) {
    if (v.isString() && v.toString().endsWith(QLatin1String(" R"))) {
        const QJsonObject o = objs.value(QStringLiteral("obj:") + v.toString()).toObject();
        return o.value(QStringLiteral("value"));
    }
    return v;
}

bool boxOf(const QJsonObject& objs, const QJsonObject& page, const QString& key, double r[4]) {
    const QJsonValue v = resolveRef(objs, inheritedKey(objs, page, key));
    if (!v.isArray()) return false;
    const QJsonArray a = v.toArray();
    if (a.size() != 4) return false;
    for (int i = 0; i < 4; ++i) {
        const QJsonValue e = resolveRef(objs, a.at(i));
        if (!e.isDouble()) return false;
        r[i] = e.toDouble();
    }
    return true;
}

bool runJson(const Input& in, const QStringList& extra, QJsonDocument* doc, Result* res) {
    PasswordFile pw(in.password);
    QStringList a = pw.args(false);
    a << QStringLiteral("--json=2") << extra << in.path;
    const Run r = runQpdf(a);
    if (!judge(r, *res)) return false;
    QJsonParseError pe;
    *doc = QJsonDocument::fromJson(r.out.toUtf8(), &pe);
    if (doc->isNull() || !doc->isObject()) {
        res->error = tr("Không đọc được cấu trúc trang của PDF.");
        return false;
    }
    return true;
}

bool pageGeometry(const Input& in, QList<PageGeom>* out, Result* res) {
    QJsonDocument doc;
    if (!runJson(in, {QStringLiteral("--json-key=pages"), QStringLiteral("--json-key=qpdf")}, &doc, res)) return false;
    const QJsonArray pages = doc.object().value(QStringLiteral("pages")).toArray();
    const QJsonArray q = doc.object().value(QStringLiteral("qpdf")).toArray();
    const QJsonObject objs = q.size() > 1 ? q.at(1).toObject() : QJsonObject();
    for (const QJsonValue& pv : pages) {
        const QString ref = pv.toObject().value(QStringLiteral("object")).toString();
        const QJsonObject dict = dictOf(objs, ref);
        PageGeom g;
        double b[4];
        // qpdf đặt lớp phủ theo TrimBox, nếu không có thì CropBox, rồi MediaBox.
        if (boxOf(objs, dict, QStringLiteral("/TrimBox"), b) || boxOf(objs, dict, QStringLiteral("/CropBox"), b) ||
            boxOf(objs, dict, QStringLiteral("/MediaBox"), b)) {
            g.w = std::fabs(b[2] - b[0]);
            g.h = std::fabs(b[3] - b[1]);
        } else {
            g.defaulted = true;
        }
        const QJsonValue rv = resolveRef(objs, inheritedKey(objs, dict, QStringLiteral("/Rotate")));
        const int rot = ((rv.toInt(0) % 360) + 360) % 360;
        if (rot == 90 || rot == 270) std::swap(g.w, g.h);
        if (g.w < 1 || g.h < 1) { g.w = 612; g.h = 792; g.defaulted = true; }
        out->append(g);
    }
    if (out->isEmpty()) {
        res->error = tr("Không đọc được danh sách trang của PDF.");
        return false;
    }
    return true;
}

// Vị trí góc dưới-trái (x, y) của khối rộng bw cao bh theo `pos` (không dùng cho Diagonal).
void placeBox(Position pos, double W, double H, double bw, double bh, double* x, double* y) {
    const double m = 28;
    switch (pos) {
        case Position::TopLeft: *x = m; *y = H - m - bh; break;
        case Position::TopCenter: *x = (W - bw) / 2; *y = H - m - bh; break;
        case Position::TopRight: *x = W - m - bw; *y = H - m - bh; break;
        case Position::BottomLeft: *x = m; *y = m; break;
        case Position::BottomCenter: *x = (W - bw) / 2; *y = m; break;
        case Position::BottomRight: *x = W - m - bw; *y = m; break;
        default: *x = (W - bw) / 2; *y = (H - bh) / 2; break;
    }
}

struct OverlayPage {
    double w, h;
    QByteArray content;
};

// Dựng tệp lớp phủ: mỗi trang có đúng kích thước nhìn thấy của trang gốc.
QByteArray buildOverlay(const QList<OverlayPage>& pages, double opacity, const ImageObj* img) {
    Builder b;
    const int cat = b.reserve(), pagesObj = b.reserve();
    const int font = b.add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    const int gs = b.add("<< /Type /ExtGState /ca " + num(opacity) + " /CA " + num(opacity) + " >>");
    int imgId = 0;
    if (img) imgId = addImageObject(b, *img);
    QList<int> kids;
    for (const OverlayPage& p : pages) {
        const int c = b.add(streamObj(QByteArray(), p.content.isEmpty() ? QByteArray(" ") : p.content));
        QByteArray res = "<< /Font << /F1 " + QByteArray::number(font) + " 0 R >> /ExtGState << /GS1 " + QByteArray::number(gs) + " 0 R >>";
        if (img) res += " /XObject << /Im1 " + QByteArray::number(imgId) + " 0 R >>";
        res += " >>";
        kids << b.add("<< /Type /Page /Parent " + QByteArray::number(pagesObj) + " 0 R /MediaBox [0 0 " + num(p.w) + " " + num(p.h) +
                      "] /Resources " + res + " /Contents " + QByteArray::number(c) + " 0 R >>");
    }
    QByteArray kidList;
    for (int k : kids) kidList += QByteArray::number(k) + " 0 R ";
    b.set(pagesObj, "<< /Type /Pages /Count " + QByteArray::number(kids.size()) + " /Kids [ " + kidList + "] >>");
    b.set(cat, "<< /Type /Catalog /Pages " + QByteArray::number(pagesObj) + " 0 R >>");
    return b.finish(cat);
}

// Chạy `qpdf in --overlay ov -- tmp` an toàn.
Result applyOverlay(const Input& in, const QByteArray& overlay, const QString& dest, bool allowReplace,
                    const QByteArray& expectedSource = {}) {
    Result res;
    QTemporaryDir td;
    if (!td.isValid()) {
        res.error = tr("Không tạo được thư mục tạm.");
        return res;
    }
    const QString ov = td.filePath(QStringLiteral("overlay.pdf"));
    QFile f(ov);
    if (!f.open(QIODevice::WriteOnly) || f.write(overlay) != overlay.size()) {
        res.error = tr("Không ghi được tệp tạm cho lớp phủ.");
        return res;
    }
    f.close();
    PasswordFile pw(in.password);
    res = writeSafely({in.path}, dest, allowReplace, [&](const QString& tmp) {
        QStringList a = pw.args();
        a << in.path << QStringLiteral("--overlay") << ov << QStringLiteral("--") << tmp;
        return a;
    },expectedSource);
    if (res.ok && !in.password.isEmpty()) res.warnings << tr("Kết quả không còn mật khẩu.");
    return res;
}

// Reuse Qt's PDF text and font-subsetting engine; qpdf overlays only the
// new page content, leaving the original PDF's vector/image content intact.
bool unicodeOverlay(const QList<PageGeom>& geo,const QSet<int>& selected,const StampOptions& opt,
                    QByteArray* output,QString* error,const QHash<int,QString>& pageText = {},bool atPoint=false) {
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        *error=tr("Cần môi trường Qt GUI để vẽ chữ Unicode.");return false;
    }
    if(geo.isEmpty() || geo.size()>2000){*error=tr("Lớp chữ Unicode hỗ trợ tối đa 2.000 trang mỗi tệp.");return false;}
    QHash<int,QString> texts;
    QSet<uint> chars;
    for(int i:selected){
        const QString text=(pageText.isEmpty()?opt.text:pageText.value(i)).normalized(QString::NormalizationForm_C);
        if(i<0||i>=geo.size()||text.trimmed().isEmpty()||text.size()>1000){
            *error=tr("Nội dung chữ trên trang không hợp lệ.");return false;
        }
        for(const auto cp:text.toUcs4()){
            if(cp<32 || (cp>=127 && cp<=159) || cp==0x2028 || cp==0x2029){
                *error=tr("Chỉ hỗ trợ chữ trên một dòng.");return false;
            }
            chars.insert(cp);
        }
        texts.insert(i,text);
    }
    for(const auto& g:geo) if(g.defaulted || !std::isfinite(g.w) || !std::isfinite(g.h) ||
        g.w<1 || g.h<1 || g.w>14400 || g.h>14400) {
        *error=tr("Không xác minh được kích thước trang cho lớp chữ Unicode.");return false;
    }
    // Offscreen and native Qt platform plugins can expose different font inventories.
    // Choose a real installed family with coverage for the whole string.
    QStringList families{QStringLiteral("Arial"),QStringLiteral("Segoe UI"),QStringLiteral("DejaVu Sans"),
                         QStringLiteral("Noto Sans"),QFontDatabase::systemFont(QFontDatabase::GeneralFont).family()};
    families.append(QFontDatabase::families());families.removeDuplicates();
    const auto installed=QFontDatabase::families();
    QFont font;bool found=false;
    for(const auto& family:families) {
        if(!installed.contains(family,Qt::CaseInsensitive))continue;
        QFont candidate(family);candidate.setPixelSize(qRound(opt.fontSize*2));
        const QFontMetricsF fm(candidate);
        bool covers=true;
        for(const auto cp:chars)if(!fm.inFontUcs4(cp)){covers=false;break;}
        if(covers){font=candidate;found=true;break;}
    }
    if(!found){
        *error=tr("Không tìm thấy phông hỗ trợ toàn bộ chữ đóng dấu (số họ phông Qt: %1).").arg(installed.size());
        return false;
    }
    const QFontMetricsF metrics(font);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if(!buffer.open(QIODevice::WriteOnly)){*error=tr("Không mở được bộ đệm PDF.");return false;}
    {
        QPdfWriter writer(&buffer);writer.setResolution(144);
        auto layoutFor=[](const PageGeom& g) {
            const QPageSize size(QSizeF(g.w,g.h),QPageSize::Point,QString(),QPageSize::ExactMatch);
            return QPageLayout(size,QPageLayout::Portrait,QMarginsF(0,0,0,0),QPageLayout::Point);
        };
        if(!writer.setPageLayout(layoutFor(geo.first()))){*error=tr("Không đặt được kích thước trang.");return false;}
        QPainter p(&writer);
        if(!p.isActive()){*error=tr("Không tạo được lớp PDF Unicode.");return false;}
        for(int i=0;i<geo.size();++i) {
            const auto& g=geo[i];
            if(i>0 && (!writer.setPageLayout(layoutFor(g)) || !writer.newPage())) {
                p.end();*error=tr("Không tạo được trang phủ tiếp theo.");return false;
            }
            if(!selected.contains(i))continue;
            const QString text=texts.value(i);
            const QRectF bounds=metrics.boundingRect(text);
            if(bounds.isEmpty()){p.end();*error=tr("Chữ trên trang rỗng.");return false;}
            const double W=g.w*2,H=g.h*2;
            const double bw=bounds.width(),bh=bounds.height();
            p.save();p.setFont(font);p.setPen(QColor::fromRgbF(opt.gray,opt.gray,opt.gray));p.setOpacity(opt.opacity);
            if(opt.pos==Position::Diagonal) {
                if((bw+bh)/std::sqrt(2.0)>qMin(W,H)){
                    p.restore();p.end();*error=tr("Chữ chéo quá lớn so với trang.");return false;
                }
                p.translate(W/2,H/2);p.rotate(-45);
                p.drawText(QPointF(-bounds.center().x(),-bounds.center().y()),text);
            }else{
                if(bw>W || bh>H){p.restore();p.end();*error=tr("Chữ không vừa trang.");return false;}
                double x=0,y=0;
                if(opt.pos==Position::Custom) {
                    x=atPoint?qBound(0.0,W*opt.xPercent/100.0-bw/2,W-bw):(W-bw)*opt.xPercent/100.0;
                    y=atPoint?qBound(0.0,H*opt.yPercent/100.0-bh/2,H-bh):(H-bh)*opt.yPercent/100.0;
                }else{
                    placeBox(opt.pos,W,H,bw,bh,&x,&y);
                    // placeBox has a bottom-left origin; Qt's origin is top-left.
                    y=H-bh-y;
                    x=qBound(0.0,x,W-bw);y=qBound(0.0,y,H-bh);
                }
                p.drawText(QPointF(x-bounds.left(),y-bounds.top()),text);
            }
            p.restore();
        }
        p.end();
    }
    if(!bytes.startsWith("%PDF-") || !bytes.right(2048).contains("%%EOF") || bytes.size()>100LL*1024*1024) {
        *error=tr("Lớp PDF Unicode không hợp lệ hoặc quá lớn.");return false;
    }
    *output=bytes;return true;
}

}  // namespace

Result addPageNumbers(const Input& in, const NumberOptions& opt, const QString& dest, bool allowReplace) {
    Result res;
    if (opt.format.trimmed().isEmpty() || opt.format.size() > 200) {
        res.error = tr("Mẫu số trang phải có nội dung, tối đa 200 ký tự.");
        return res;
    }
    if (!std::isfinite(opt.fontSize)||!std::isfinite(opt.gray)||opt.start<0||opt.start>100000||
        opt.fontSize < 4 || opt.fontSize > 72 || opt.gray < 0 || opt.gray > 1) {
        res.error = tr("Cỡ chữ phải từ 4 đến 72 và độ xám từ 0 đến 1.");
        return res;
    }
    if (opt.pos < Position::TopLeft || opt.pos > Position::BottomRight) {
        res.error = tr("Hãy chọn một trong sáu vị trí đánh số trang.");
        return res;
    }
    const Info inf = info(in.path, in.password);
    if (!inf.ok) {
        res.error = inf.error;
        res.needPassword = inf.needPassword;
        return res;
    }
    QString perr;
    const QList<int> idx = parsePages(opt.pages, inf.pages, &perr);
    if (idx.isEmpty()) {
        res.error = perr;
        return res;
    }
    QList<PageGeom> geo;
    if (!pageGeometry(in, &geo, &res)) return res;
    if (geo.size() != inf.pages) {
        res.error = tr("Số trang đọc được không khớp, đã hủy.");
        return res;
    }
    QHash<int, int> order;  // chỉ số trang -> thứ tự trong phần được chọn
    for (int i = 0; i < idx.size(); ++i) order.insert(idx[i], i);
    const qint64 lastNumber = qint64(opt.start) + idx.size() - 1;
    auto numberText=[&](int i){
        QString t=opt.format;
        t.replace(QLatin1String("{n}"),QString::number(qint64(opt.start)+order.value(i)));
        t.replace(QLatin1String("{total}"),QString::number(lastNumber));
        return t;
    };
    if(!isPrintableAscii(opt.format)){
        if(geo.size()>2000){res.error=tr("Đánh số Unicode hỗ trợ tối đa 2.000 trang.");return res;}
        StampOptions style;style.pos=opt.pos;style.fontSize=opt.fontSize;style.gray=opt.gray;style.opacity=1;
        QHash<int,QString> texts;QSet<int> selected;
        for(int i:idx){selected.insert(i);texts.insert(i,numberText(i));}
        QByteArray overlay;
        if(!unicodeOverlay(geo,selected,style,&overlay,&res.error,texts))return res;
        return applyOverlay(in,overlay,dest,allowReplace);
    }
    QList<OverlayPage> ops;
    QStringList defaulted;
    for (int i = 0; i < geo.size(); ++i) {
        OverlayPage op{geo[i].w, geo[i].h, QByteArray()};
        if (geo[i].defaulted) defaulted << QString::number(i + 1);
        if (order.contains(i)) {
            const QByteArray text = numberText(i).toLatin1();
            const double tw = textWidth(text, opt.fontSize);
            // Reserve descent and ascent around the Helvetica baseline. Reject
            // oversize content instead of successfully exporting clipped labels.
            const double bh=opt.fontSize*1.25;
            if(!std::isfinite(tw)||tw>op.w||bh>op.h){
                res.error=tr("Số trang không vừa trang %1; hãy giảm cỡ chữ hoặc rút ngắn mẫu.").arg(i+1);return res;
            }
            double x, y;
            placeBox(opt.pos, op.w, op.h, tw, bh, &x, &y);
            x=qBound(0.0,x,op.w-tw);
            y=qBound(0.0,y,op.h-bh)+opt.fontSize*0.25;
            op.content = num(opt.gray) + " g BT /F1 " + num(opt.fontSize) + " Tf " + num(x) + " " + num(y) + " Td " + pdfString(text) + " Tj ET";
        }
        ops.append(op);
    }
    res = applyOverlay(in, buildOverlay(ops, 1.0, nullptr), dest, allowReplace);
    if (res.ok && !defaulted.isEmpty())
        res.warnings << tr("Không đọc được cỡ giấy của trang %1; đã dùng cỡ Letter nên vị trí số có thể lệch.").arg(defaulted.join(QLatin1Char(',')));
    return res;
}

Result stamp(const Input& in, const StampOptions& opt, const QString& dest, bool allowReplace) {
    Result res;
    const bool useImage = opt.text.isEmpty();
    if (useImage && opt.imagePath.isEmpty()) {
        res.error = tr("Chưa có chữ hoặc ảnh để đóng dấu.");
        return res;
    }
    if (!useImage && (opt.text.trimmed().isEmpty() || opt.text.size()>200)) {
        res.error=tr("Chữ đóng dấu phải có nội dung, tối đa 200 ký tự.");return res;
    }
    if (!std::isfinite(opt.opacity) || !std::isfinite(opt.gray) || !std::isfinite(opt.fontSize) || !std::isfinite(opt.widthPercent) ||
        opt.opacity <= 0 || opt.opacity > 1 || opt.gray < 0 || opt.gray > 1 || opt.fontSize < 4 || opt.fontSize > 400 ||
        opt.widthPercent < 1 || opt.widthPercent > 100 ||
        !std::isfinite(opt.xPercent) || !std::isfinite(opt.yPercent) || opt.xPercent < 0 || opt.xPercent > 100 || opt.yPercent < 0 || opt.yPercent > 100) {
        res.error = tr("Thông số đóng dấu không hợp lệ (độ đậm 0–1, độ xám 0–1, cỡ chữ 4–400, bề rộng ảnh 1–100%).");
        return res;
    }
    ImageObj im;
    if (useImage) {
        QString e;
        if (!loadImage(opt.imagePath, &im, &e)) {
            res.error = e;
            return res;
        }
        if (sameFile(opt.imagePath, dest)) {
            res.error = tr("Không được lưu đè lên ảnh dùng để đóng dấu.");
            return res;
        }
    }
    const Info inf = info(in.path, in.password);
    if (!inf.ok) {
        res.error = inf.error;
        res.needPassword = inf.needPassword;
        return res;
    }
    QString perr;
    const QList<int> idx = parsePages(opt.pages, inf.pages, &perr);
    if (idx.isEmpty()) {
        res.error = perr;
        return res;
    }
    QList<PageGeom> geo;
    if (!pageGeometry(in, &geo, &res)) return res;
    if (geo.size() != inf.pages) {
        res.error = tr("Số trang đọc được không khớp, đã hủy.");
        return res;
    }
    QSet<int> sel;
    for (int i : idx) sel.insert(i);
    if(!useImage && !isPrintableAscii(opt.text)) {
        QByteArray overlay;
        if(!unicodeOverlay(geo,sel,opt,&overlay,&res.error))return res;
        return applyOverlay(in,overlay,dest,allowReplace);
    }
    const double kPi = 3.14159265358979323846;
    const double c45 = std::cos(kPi / 4), s45 = std::sin(kPi / 4);
    QList<OverlayPage> ops;
    for (int i = 0; i < geo.size(); ++i) {
        OverlayPage op{geo[i].w, geo[i].h, QByteArray()};
        if (sel.contains(i)) {
            if (!useImage) {
                const QByteArray text = opt.text.toLatin1();
                const double tw = textWidth(text, opt.fontSize);
                const double bh=opt.fontSize*1.25;
                const double diagonal=(tw+bh)/std::sqrt(2.0);
                if(!std::isfinite(tw)|| (opt.pos==Position::Diagonal
                    ? diagonal>qMin(op.w,op.h) : tw>op.w||bh>op.h)){
                    res.error=tr("Chữ đóng dấu không vừa trang %1; hãy giảm cỡ chữ.").arg(i+1);return res;
                }
                const QByteArray color = num(opt.gray) + " g /GS1 gs ";
                if (opt.pos == Position::Diagonal) {
                    op.content = "q " + color + num(c45) + " " + num(s45) + " " + num(-s45) + " " + num(c45) + " " + num(op.w / 2) + " " + num(op.h / 2) +
                                 " cm BT /F1 " + num(opt.fontSize) + " Tf " + num(-tw / 2) + " " + num(-opt.fontSize * 0.35) + " Td " + pdfString(text) + " Tj ET Q";
                } else {
                    double x, y;
                    if (opt.pos == Position::Custom) {
                        if (geo[i].defaulted) { res.error = tr("Không xác minh được kích thước trang."); return res; }
                        x = (op.w - tw) * opt.xPercent / 100.0;
                        y = (op.h - bh) * (1.0 - opt.yPercent / 100.0);
                    } else {
                        placeBox(opt.pos, op.w, op.h, tw, bh, &x, &y);
                        x=qBound(0.0,x,op.w-tw);y=qBound(0.0,y,op.h-bh);
                    }
                    y+=opt.fontSize*0.25;
                    op.content = "q " + color + "BT /F1 " + num(opt.fontSize) + " Tf " + num(x) + " " + num(y) + " Td " + pdfString(text) + " Tj ET Q";
                }
            } else {
                double w = op.w * opt.widthPercent / 100.0;
                double h = w * im.h / im.w;
                if (h > op.h * 0.9) { h = op.h * 0.9; w = h * im.w / im.h; }
                if (opt.pos == Position::Diagonal) {
                    const double a = w * c45, b = w * s45, c = -h * s45, d = h * c45;
                    const double e = op.w / 2 - (a + c) / 2, f = op.h / 2 - (b + d) / 2;
                    op.content = "q /GS1 gs " + num(a) + " " + num(b) + " " + num(c) + " " + num(d) + " " + num(e) + " " + num(f) + " cm /Im1 Do Q";
                } else {
                    double x, y;
                    if (opt.pos == Position::Custom) {
                        if (geo[i].defaulted) { res.error = tr("Không xác minh được kích thước trang."); return res; }
                        x = (op.w - w) * opt.xPercent / 100.0;
                        y = (op.h - h) * (1.0 - opt.yPercent / 100.0);
                    } else placeBox(opt.pos, op.w, op.h, w, h, &x, &y);
                    op.content = "q /GS1 gs " + num(w) + " 0 0 " + num(h) + " " + num(x) + " " + num(y) + " cm /Im1 Do Q";
                }
            }
        }
        ops.append(op);
    }
    res = applyOverlay(in, buildOverlay(ops, opt.opacity, useImage ? &im : nullptr), dest, allowReplace);
    if (res.ok && useImage && im.orient != 1) res.warnings << tr("Ảnh có hướng xoay EXIF; hướng này không được áp dụng khi đóng dấu.");
    return res;
}

Result insertPageText(const Input& in,int page,double x,double y,const QString& text,double fontSize,
                      const QByteArray& expectedSource,const QString& dest){
    Result r;
    if(expectedSource.size()!=32||fingerprint(in.path)!=expectedSource){r.error=tr("PDF nguồn đã thay đổi.");return r;}
    if(text.trimmed().isEmpty()||text.size()>200||!std::isfinite(x)||!std::isfinite(y)||x<0||x>1||y<0||y>1||
        !std::isfinite(fontSize)||fontSize<6||fontSize>72){r.error=tr("Chữ, cỡ hoặc vị trí không hợp lệ.");return r;}
    const auto inf=info(in.path,in.password);
    if(!inf.ok||inf.encrypted){r.error=tr("Chèn chữ chỉ hỗ trợ PDF không mã hóa.");return r;}
    QList<PageGeom> geo;
    if(!pageGeometry(in,&geo,&r))return r;
    if(page<1||page>inf.pages||geo.size()!=inf.pages){r.error=tr("Trang không hợp lệ.");return r;}
    StampOptions opt;opt.text=text;opt.pos=Position::Custom;opt.fontSize=fontSize;opt.gray=0;opt.opacity=1;
    opt.xPercent=x*100;opt.yPercent=y*100;
    QByteArray overlay;
    if(!unicodeOverlay(geo,QSet<int>{page-1},opt,&overlay,&r.error,{},true))return r;
    r=applyOverlay(in,overlay,dest,false,expectedSource);
    if(r.ok)r.warnings<<tr("Chữ mới là lớp vector có thể chọn và sao chép, chưa hỗ trợ sửa lại như đối tượng chữ độc lập.");
    return r;
}

Result imagesToPdf(const QStringList& images, const ImageOptions& opt, const QString& dest, bool allowReplace) {
    Result res;
    if (images.isEmpty()) {
        res.error = tr("Chưa chọn ảnh nào.");
        return res;
    }
    if (images.size() > 500) {
        res.error = tr("Tối đa 500 ảnh mỗi lần.");
        return res;
    }
    if (opt.dpi < 30 || opt.dpi > 1200) {
        res.error = tr("Độ phân giải phải từ 30 đến 1200 dpi.");
        return res;
    }
    Builder b;
    const int cat = b.reserve(), pagesObj = b.reserve();
    QList<int> kids;
    for (const QString& path : images) {
        ImageObj im;
        QString e;
        if (!loadImage(path, &im, &e)) {
            res.error = e;
            return res;
        }
        // Hướng EXIF: 3, 6, 8 áp dụng bằng /Rotate của trang; các kiểu lật gương chỉ cảnh báo.
        int rot = 0;
        if (im.orient == 3) rot = 180;
        else if (im.orient == 6) rot = 90;
        else if (im.orient == 8) rot = 270;
        else if (im.orient != 1)
            res.warnings << tr("Ảnh \"%1\" có hướng lật gương trong EXIF; không áp dụng, ảnh có thể bị lật.").arg(QFileInfo(path).fileName());
        double PW, PH, x = 0, y = 0, w, h;
        if (opt.fitA4) {
            const double aw = 595.276, ah = 841.89;
            const bool landscapeShown = (rot == 90 || rot == 270) ? (im.w > im.h) == false : (im.w > im.h);
            const double dispW = landscapeShown ? ah : aw, dispH = landscapeShown ? aw : ah;
            PW = (rot == 90 || rot == 270) ? dispH : dispW;
            PH = (rot == 90 || rot == 270) ? dispW : dispH;
            const double s = std::min(PW / im.w, PH / im.h);
            w = im.w * s;
            h = im.h * s;
            x = (PW - w) / 2;
            y = (PH - h) / 2;
        } else {
            PW = w = im.w * 72.0 / opt.dpi;
            PH = h = im.h * 72.0 / opt.dpi;
        }
        const int imgId = addImageObject(b, im);
        const int c = b.add(streamObj(QByteArray(), "q " + num(w) + " 0 0 " + num(h) + " " + num(x) + " " + num(y) + " cm /Im1 Do Q"));
        kids << b.add("<< /Type /Page /Parent " + QByteArray::number(pagesObj) + " 0 R /MediaBox [0 0 " + num(PW) + " " + num(PH) + "] /Rotate " +
                      QByteArray::number(rot) + " /Resources << /XObject << /Im1 " + QByteArray::number(imgId) + " 0 R >> >> /Contents " +
                      QByteArray::number(c) + " 0 R >>");
        if (b.bytes() > 1500LL * 1024 * 1024) {
            res.error = tr("Tổng dung lượng ảnh quá lớn (trên 1,5 GB); hãy chia thành nhiều lần.");
            return res;
        }
    }
    QByteArray kidList;
    for (int k : kids) kidList += QByteArray::number(k) + " 0 R ";
    b.set(pagesObj, "<< /Type /Pages /Count " + QByteArray::number(kids.size()) + " /Kids [ " + kidList + "] >>");
    b.set(cat, "<< /Type /Catalog /Pages " + QByteArray::number(pagesObj) + " 0 R >>");
    const QByteArray pdf = b.finish(cat);

    QTemporaryDir td;
    if (!td.isValid()) {
        res.error = tr("Không tạo được thư mục tạm.");
        return res;
    }
    const QString scratch = td.filePath(QStringLiteral("raw.pdf"));
    QFile f(scratch);
    if (!f.open(QIODevice::WriteOnly) || f.write(pdf) != pdf.size()) {
        res.error = tr("Không ghi được tệp tạm.");
        return res;
    }
    f.close();
    const QStringList warnKeep = res.warnings;
    res = writeSafely(images, dest, allowReplace, [&](const QString& tmp) {
        // qpdf đọc lại bản dựng, kiểm tra cấu trúc rồi ghi ra tệp tạm chuẩn.
        return QStringList{scratch, tmp};
    });
    if (res.ok) res.warnings = warnKeep + res.warnings;
    return res;
}

namespace {

// Trong luồng nội dung có lệnh vẽ (chữ, đường, ảnh, tô) hay không. Bỏ chuỗi, chú thích và tên.
bool hasPaintingOps(const QByteArray& c) {
    static const QSet<QByteArray> paint = {"S", "s", "f", "F", "f*", "B", "B*", "b", "b*", "sh", "Do", "Tj", "TJ", "'", "\"", "BI"};
    const int n = c.size();
    int i = 0;
    auto isWs = [](char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f' || ch == '\0'; };
    auto isDelim = [](char ch) { return std::strchr("()<>[]{}/%", ch) != nullptr; };
    while (i < n) {
        const char ch = c[i];
        if (isWs(ch)) { ++i; continue; }
        if (ch == '%') { while (i < n && c[i] != '\n' && c[i] != '\r') ++i; continue; }
        if (ch == '(') {
            int depth = 1;
            ++i;
            while (i < n && depth > 0) {
                if (c[i] == '\\') ++i;
                else if (c[i] == '(') ++depth;
                else if (c[i] == ')') --depth;
                ++i;
            }
            continue;
        }
        if (ch == '<') {
            if (i + 1 < n && c[i + 1] == '<') { i += 2; continue; }
            while (i < n && c[i] != '>') ++i;
            ++i;
            continue;
        }
        if (ch == '>' || ch == '[' || ch == ']' || ch == '{' || ch == '}') { ++i; continue; }
        if (ch == '/') {
            ++i;
            while (i < n && !isWs(c[i]) && !isDelim(c[i])) ++i;
            continue;
        }
        int j = i;
        while (j < n && !isWs(c[j]) && !isDelim(c[j])) ++j;
        if (j == i) { ++i; continue; }
        if (paint.contains(c.mid(i, j - i))) return true;
        i = j;
    }
    return false;
}

int objNumber(const QString& ref) { return ref.section(QLatin1Char(' '), 0, 0).toInt(); }

}  // namespace

BlankReport findBlankPages(const Input& in) {
    BlankReport br;
    br.sourceSha256=sourceSha256(in.path);
    if(br.sourceSha256.isEmpty()){br.error=tr("Không đọc được tệp nguồn để xác minh nội dung.");return br;}
    br.notes << tr("Chỉ phát hiện trang không có nội dung. Trang trông trắng nhưng có ảnh quét hoặc ô tô nền trắng "
                   "KHÔNG được phát hiện.");
    const Info inf = info(in.path, in.password);
    if (!inf.ok) {
        br.error = inf.error;
        br.needPassword = inf.needPassword;
        return br;
    }
    br.pages = inf.pages;
    Result tmp;
    QJsonDocument doc;
    if (!runJson(in, {QStringLiteral("--json-key=pages"), QStringLiteral("--json-key=qpdf")}, &doc, &tmp)) {
        br.error = tmp.error;
        br.needPassword = tmp.needPassword;
        return br;
    }
    const QJsonArray pages = doc.object().value(QStringLiteral("pages")).toArray();
    const QJsonArray q = doc.object().value(QStringLiteral("qpdf")).toArray();
    const QJsonObject objs = q.size() > 1 ? q.at(1).toObject() : QJsonObject();
    if (pages.size() != inf.pages) {
        br.error = tr("Số trang đọc được không khớp, đã hủy.");
        return br;
    }
    QList<QList<int>> contents;
    QList<bool> annots;
    QSet<int> need;
    for (const QJsonValue& pv : pages) {
        const QJsonObject po = pv.toObject();
        QList<int> ids;
        for (const QJsonValue& c : po.value(QStringLiteral("contents")).toArray()) {
            const int id = objNumber(c.toString());
            if (id > 0) { ids << id; need.insert(id); }
        }
        contents << ids;
        const QJsonObject dict = dictOf(objs, po.value(QStringLiteral("object")).toString());
        const QJsonValue an = resolveRef(objs, dict.value(QStringLiteral("/Annots")));
        annots << (an.isArray() && !an.toArray().isEmpty());
    }
    // Lấy dữ liệu luồng (đã giải nén) theo từng lô để dòng lệnh không quá dài.
    QHash<int, QByteArray> data;
    QSet<int> failed;
    const QList<int> ids = QList<int>(need.begin(), need.end());
    for (int off = 0; off < ids.size(); off += 100) {
        QStringList extra{QStringLiteral("--json-key=qpdf"), QStringLiteral("--json-stream-data=inline")};
        for (int k = off; k < qMin(off + 100, int(ids.size())); ++k) extra << QStringLiteral("--json-object=%1").arg(ids[k]);
        QJsonDocument d2;
        Result t2;
        if (!runJson(in, extra, &d2, &t2)) {
            br.error = t2.error;
            br.needPassword = t2.needPassword;
            return br;
        }
        const QJsonArray q2 = d2.object().value(QStringLiteral("qpdf")).toArray();
        const QJsonObject o2 = q2.size() > 1 ? q2.at(1).toObject() : QJsonObject();
        for (auto it = o2.begin(); it != o2.end(); ++it) {
            if (!it.key().startsWith(QLatin1String("obj:"))) continue;
            const int id = objNumber(it.key().mid(4));
            const QJsonObject st = it.value().toObject().value(QStringLiteral("stream")).toObject();
            if (st.contains(QStringLiteral("data"))) data.insert(id, QByteArray::fromBase64(st.value(QStringLiteral("data")).toString().toLatin1()));
            else failed.insert(id);
        }
    }
    for (int i = 0; i < contents.size(); ++i) {
        if (annots[i]) continue;
        QByteArray all;
        bool unknown = false;
        for (int id : contents[i]) {
            if (!data.contains(id) || failed.contains(id)) { unknown = true; break; }
            all += data.value(id);
            all += '\n';
        }
        if (unknown) {
            br.notes << tr("Trang %1: không đọc được nội dung nên không kết luận.").arg(i + 1);
            continue;
        }
        if (!hasPaintingOps(all)) br.blank << i;
    }
    if(sourceSha256(in.path)!=br.sourceSha256){
        br.error=tr("Tệp nguồn thay đổi trong lúc phân tích trang trắng.");return br;
    }
    br.ok = true;
    return br;
}

Result removeBlankPages(const Input& in, const QString& dest, bool allowReplace, const BlankReport* confirmed) {
    Result res;
    const BlankReport br = findBlankPages(in);
    if (!br.ok) {
        res.error = br.error;
        res.needPassword = br.needPassword;
        return res;
    }
    if (confirmed && (!confirmed->ok || confirmed->sourceSha256.size()!=32 ||
        br.sourceSha256!=confirmed->sourceSha256 || br.pages != confirmed->pages || br.blank != confirmed->blank)) {
        res.error = tr("Tệp nguồn hoặc danh sách trang trắng đã thay đổi kể từ lúc xác nhận. Hãy kiểm tra lại.");
        return res;
    }
    if (br.blank.isEmpty()) {
        res.error = tr("Không tìm thấy trang trắng (không có nội dung) nào để bỏ.");
        return res;
    }
    if (br.blank.size() >= br.pages) {
        res.error = tr("Mọi trang đều không có nội dung; không bỏ để tránh tạo tệp rỗng.");
        return res;
    }
    QList<int> keep;
    const QSet<int> bl(br.blank.begin(), br.blank.end());
    for (int i = 0; i < br.pages; ++i)
        if (!bl.contains(i)) keep << i;
    PasswordFile pw(in.password);
    res = writeSafely({in.path}, dest, allowReplace, [&](const QString& tmp) {
        QStringList a = pw.args();
        a << in.path << QStringLiteral("--pages") << QStringLiteral(".") << rangeFromIndexes(keep) << QStringLiteral("--") << tmp;
        return a;
    },br.sourceSha256);
    if (res.ok) {
        res.warnings << tr("Đã bỏ %1 trang không có nội dung.").arg(br.blank.size());
        res.warnings << br.notes.first();
        if (!in.password.isEmpty()) res.warnings << tr("Kết quả không còn mật khẩu.");
    }
    return res;
}

namespace {
struct EditablePdf {
    QJsonObject meta,objects,catalog,form;
    QJsonArray pages;
    QString catalogRef,formRef;
    QByteArray sha;
};
bool loadEditable(const Input& in,EditablePdf* e,Result* r){
    e->sha=sourceSha256(in.path);
    if(e->sha.isEmpty()){r->error=tr("Không đọc được nguồn.");return false;}
    const auto inf=info(in.path,in.password);
    if(!inf.ok){r->error=inf.error;r->needPassword=inf.needPassword;return false;}
    if(inf.encrypted){r->error=tr("Chưa hỗ trợ sửa PDF mã hóa.");return false;}
    QJsonDocument doc;
    if(!runJson(in,{QStringLiteral("--json-key=pages"),QStringLiteral("--json-key=qpdf")},&doc,r))return false;
    const auto q=doc.object().value(QStringLiteral("qpdf")).toArray();
    if(q.size()!=2||sourceSha256(in.path)!=e->sha){r->error=tr("Cấu trúc hoặc nguồn PDF đã thay đổi.");return false;}
    e->meta=q.at(0).toObject();e->objects=q.at(1).toObject();e->pages=doc.object().value(QStringLiteral("pages")).toArray();
    for(auto it=e->objects.constBegin();it!=e->objects.constEnd();++it){
        const auto d=it.value().toObject().value(QStringLiteral("value")).toObject();
        if(d.contains(QStringLiteral("/ByteRange"))||d.value(QStringLiteral("/Type")).toString()==QLatin1String("/Sig")){
            r->error=tr("PDF có chữ ký số; không chỉnh sửa.");return false;
        }
    }
    const auto trailer=e->objects.value(QStringLiteral("trailer")).toObject().value(QStringLiteral("value")).toObject();
    e->catalogRef=trailer.value(QStringLiteral("/Root")).toString();e->catalog=dictOf(e->objects,e->catalogRef);
    if(e->catalog.isEmpty()||e->catalog.contains(QStringLiteral("/Perms"))){r->error=tr("Catalog hoặc quyền PDF chưa hỗ trợ.");return false;}
    const auto form=e->catalog.value(QStringLiteral("/AcroForm"));
    if(form.isString())e->formRef=form.toString();
    e->form=resolveRef(e->objects,form).toObject();return true;
}
QJsonObject wrapped(const QJsonValue& v){return {{QStringLiteral("value"),v}};}
Result updatePdf(const Input& in,const EditablePdf& e,const QJsonObject& updates,const QString& dest,bool appearances=false){
    Result r;QTemporaryDir tmp;
    if(!tmp.isValid()){r.error=tr("Không tạo được thư mục tạm.");return r;}
    const QString patch=tmp.filePath(QStringLiteral("update.json"));
    const auto data=QJsonDocument(QJsonObject{{QStringLiteral("qpdf"),QJsonArray{e.meta,updates}}}).toJson(QJsonDocument::Compact);
    QFile file(patch);
    if(!file.open(QIODevice::WriteOnly)||file.write(data)!=data.size()){r.error=tr("Không ghi được cập nhật PDF.");return r;}
    file.close();
    return writeSafely({in.path},dest,false,[&](const QString& out){
        QStringList args{in.path,QStringLiteral("--update-from-json=")+patch};
        if(appearances)args<<QStringLiteral("--generate-appearances");
        args<<out;return args;
    },e.sha);
}
QString pdfString(const QJsonValue& v){const auto s=v.toString();return s.startsWith(QLatin1String("u:"))?s.mid(2):QString();}
bool formText(const QString& value){
    if(value.size()>500)return false;
    for(const QChar ch:value)if(ch!=QLatin1Char(' ')&&
        (!ch.isPrint()||ch.isSpace()||ch.isSurrogate()||ch.category()==QChar::Other_PrivateUse||
         ch.category()==QChar::Other_NotAssigned))return false;
    return true;
}
// Build an explicit normal appearance using font outlines. /V remains
// Unicode and editable; the appearance itself contains vector glyph paths.
bool formAppearance(const EditablePdf& e,const QJsonObject& field,const QString& value,
                    QJsonObject* appearance,QString* error){
    const auto rect=resolveRef(e.objects,field.value(QStringLiteral("/Rect"))).toArray();
    if(rect.size()!=4){*error=tr("Khung trường form không hợp lệ.");return false;}
    double b[4];
    for(int i=0;i<4;++i){
        if(!rect.at(i).isDouble()||!std::isfinite(rect.at(i).toDouble())){
            *error=tr("Tọa độ trường form không hợp lệ.");return false;
        }
        b[i]=rect.at(i).toDouble();
    }
    const double w=b[2]-b[0],h=b[3]-b[1];
    const auto mk=resolveRef(e.objects,field.value(QStringLiteral("/MK"))).toObject();
    if(w<6||h<6||w>14400||h>14400||mk.value(QStringLiteral("/R")).toInt()!=0){
        *error=tr("Chưa hỗ trợ khung form xoay hoặc kích thước không hợp lệ.");return false;
    }
    auto num=[](double n){return QByteArray::number(n,'f',4);};
    auto xy=[&](double x,double y){return num(x)+" "+num(y)+" ";};
    QByteArray stream="q\n0 0 "+xy(w,h)+"re W n\n";
    auto rgb=[&](const QJsonValue& v,QByteArray* out){
        const auto a=v.toArray();
        if(a.size()!=1&&a.size()!=3)return false;
        for(const auto& n:a)if(!n.isDouble()||n.toDouble()<0||n.toDouble()>1)return false;
        if(a.size()==1)*out=num(a[0].toDouble())+" g\n";
        else *out=xy(a[0].toDouble(),a[1].toDouble())+num(a[2].toDouble())+" rg\n";
        return true;
    };
    QByteArray color;
    if(rgb(mk.value(QStringLiteral("/BG")),&color))stream+=color+"0 0 "+xy(w,h)+"re f\n";
    if(rgb(mk.value(QStringLiteral("/BC")),&color)){
        // Use an inset one-point vector border, without changing widget geometry.
        stream+=color+"0.5 0.5 "+xy(w-1,h-1)+"re 1 1 "+xy(w-2,h-2)+"re f*\n";
    }
    if(!value.trimmed().isEmpty()){
        QStringList families{QStringLiteral("Arial"),QStringLiteral("Segoe UI"),QStringLiteral("DejaVu Sans"),QStringLiteral("Noto Sans")};
        families.append(QFontDatabase::families());families.removeDuplicates();
        QFont font;bool found=false;
        const auto available=QFontDatabase::families();
        for(const auto& family:families){
            if(!available.contains(family,Qt::CaseInsensitive))continue;
            QFont candidate(family);candidate.setPixelSize(100);
            QFontMetricsF fm(candidate);bool covers=true;
            for(const auto cp:value.toUcs4())if(!fm.inFontUcs4(cp)){covers=false;break;}
            if(covers){font=candidate;found=true;break;}
        }
        if(!found){*error=tr("Không có phông hỗ trợ toàn bộ chữ đã nhập.");return false;}
        QPainterPath glyphs;glyphs.addText(QPointF(0,0),font,value);
        const QRectF bounds=glyphs.boundingRect();
        if(bounds.isEmpty()||glyphs.elementCount()>100000){
            *error=tr("Không tạo được hình hiển thị chữ.");return false;
        }
        const double scale=qMin((w-4)/bounds.width(),qMin((h-4)/bounds.height(),.14));
        if(!std::isfinite(scale)||scale<=0){*error=tr("Chữ không vừa khung form.");return false;}
        const int align=field.value(QStringLiteral("/Q")).toInt();
        const double inkWidth=bounds.width()*scale;
        const double left=align==1?(w-inkWidth)/2:align==2?w-2-inkWidth:2;
        QTransform transform(scale,0,0,-scale,left-bounds.left()*scale,
                             (h+bounds.height()*scale)/2+bounds.top()*scale);
        const auto path=transform.map(glyphs);
        stream+="0 g\n";
        for(int i=0;i<path.elementCount();++i){
            const auto p=path.elementAt(i);
            if(p.isMoveTo())stream+=xy(p.x,p.y)+"m\n";
            else if(p.isLineTo())stream+=xy(p.x,p.y)+"l\n";
            else if(p.type==QPainterPath::CurveToElement&&i+2<path.elementCount()){
                const auto a=path.elementAt(++i),b=path.elementAt(++i);
                stream+=xy(p.x,p.y)+xy(a.x,a.y)+xy(b.x,b.y)+"c\n";
            }else{*error=tr("Không tạo được đường nét chữ.");return false;}
        }
        stream+=path.fillRule()==Qt::OddEvenFill?"f*\n":"f\n";
    }
    stream+="Q\n";
    const QJsonObject dict{{QStringLiteral("/Type"),QStringLiteral("/XObject")},
        {QStringLiteral("/Subtype"),QStringLiteral("/Form")},{QStringLiteral("/FormType"),1},
        {QStringLiteral("/BBox"),QJsonArray{0,0,w,h}},{QStringLiteral("/Resources"),QJsonObject{}}};
    *appearance=QJsonObject{{QStringLiteral("stream"),QJsonObject{
        {QStringLiteral("dict"),dict},{QStringLiteral("data"),QString::fromLatin1(stream.toBase64())}}}};
    return true;
}
bool simpleFields(const EditablePdf& e,TextForm* out,QHash<QString,QString>* refs){
    if(e.form.isEmpty()||e.form.contains(QStringLiteral("/XFA"))){out->error=tr("Không có AcroForm đơn giản hoặc form XFA chưa hỗ trợ.");return false;}
    const auto list=resolveRef(e.objects,e.form.value(QStringLiteral("/Fields"))).toArray();
    for(const auto& item:list){
        const QString ref=item.toString();const auto d=dictOf(e.objects,ref);
        const int flags=d.value(QStringLiteral("/Ff")).toInt();
        const QString name=pdfString(d.value(QStringLiteral("/T"))),value=pdfString(d.value(QStringLiteral("/V")));
        if(d.value(QStringLiteral("/FT")).toString()!=QLatin1String("/Tx")||d.contains(QStringLiteral("/Kids"))||
           d.value(QStringLiteral("/Subtype")).toString()!=QLatin1String("/Widget")||(flags&~6)!=0||
           d.contains(QStringLiteral("/AA"))||d.contains(QStringLiteral("/RV"))||name.isEmpty()||refs->contains(name)||
           !formText(value)||(d.contains(QStringLiteral("/V"))&&!d.value(QStringLiteral("/V")).toString().startsWith(QLatin1String("u:")))){
            out->error=tr("Chỉ hỗ trợ form phẳng gồm trường chữ một dòng, không có trường phức tạp.");return false;
        }
        refs->insert(name,ref);out->names<<name;out->values<<value;
    }
    if(out->names.isEmpty()){out->error=tr("Không có trường chữ hỗ trợ.");return false;}
    return true;
}
}
Result addTextNote(const Input& in,int page,double xPercent,double yPercent,const QString& text,const QString& dest,
                   const QByteArray& expectedSource,bool centerAtPoint){
    Result r;
    if(text.trimmed().isEmpty()||text.size()>2000||!std::isfinite(xPercent)||!std::isfinite(yPercent)||xPercent<0||xPercent>100||yPercent<0||yPercent>100){
        r.error=tr("Nội dung hoặc vị trí chú thích không hợp lệ.");return r;}
    EditablePdf e;if(!loadEditable(in,&e,&r))return r;
    if((centerAtPoint&&expectedSource.size()!=32)||(!expectedSource.isEmpty()&&e.sha!=expectedSource)){
        r.error=tr("PDF nguồn đã thay đổi. Hãy chọn lại vị trí chú thích.");return r;
    }
    if(page<1||page>e.pages.size()){r.error=tr("Trang không hợp lệ.");return r;}
    const QString ref=e.pages.at(page-1).toObject().value(QStringLiteral("object")).toString();
    auto d=dictOf(e.objects,ref);double b[4];
    const int rot=resolveRef(e.objects,inheritedKey(e.objects,d,QStringLiteral("/Rotate"))).toInt();
    if(rot%360!=0||(!boxOf(e.objects,d,QStringLiteral("/CropBox"),b)&&!boxOf(e.objects,d,QStringLiteral("/MediaBox"),b))||
       b[2]-b[0]<24||b[3]-b[1]<24){r.error=tr("Chưa hỗ trợ trang xoay hoặc kích thước không hợp lệ.");return r;}
    for(double n:b)if(!std::isfinite(n)){r.error=tr("Kích thước trang không hợp lệ.");return r;}
    QJsonArray annots;
    if(d.contains(QStringLiteral("/Annots"))){
        const auto existing=resolveRef(e.objects,d.value(QStringLiteral("/Annots")));
        if(!existing.isArray()){r.error=tr("Danh sách chú thích không hợp lệ.");return r;}
        annots=existing.toArray();
    }
    const int max=e.meta.value(QStringLiteral("maxobjectid")).toInt(-1);
    if(max<1||max>=2000000000){r.error=tr("Không xác minh được số đối tượng PDF.");return r;}
    const QString noteRef=QString::number(max+1)+QStringLiteral(" 0 R");
    const double x=centerAtPoint?qBound(b[0],b[0]+(b[2]-b[0])*xPercent/100-12,b[2]-24):
        b[0]+(b[2]-b[0]-24)*xPercent/100;
    const double y=centerAtPoint?qBound(b[1],b[3]-(b[3]-b[1])*yPercent/100-12,b[3]-24):
        b[3]-24-(b[3]-b[1]-24)*yPercent/100;
    const QJsonObject note{{QStringLiteral("/Type"),QStringLiteral("/Annot")},{QStringLiteral("/Subtype"),QStringLiteral("/Text")},
        {QStringLiteral("/Rect"),QJsonArray{x,y,x+24,y+24}},{QStringLiteral("/Contents"),QStringLiteral("u:")+text},
        {QStringLiteral("/Name"),QStringLiteral("/Note")},{QStringLiteral("/C"),QJsonArray{1.0,0.8,0.0}},
        {QStringLiteral("/Open"),false},{QStringLiteral("/P"),ref}};
    annots.append(noteRef);d.insert(QStringLiteral("/Annots"),annots);
    return updatePdf(in,e,QJsonObject{{QStringLiteral("obj:")+ref,wrapped(d)},{QStringLiteral("obj:")+noteRef,wrapped(note)}},dest);
}
Result addTextMarkup(const Input& in,int page,const QList<QRectF>& bounds,MarkupKind kind,
                     const QByteArray& expectedSource,const QString& dest){
    Result r;
    if(expectedSource.size()!=32||bounds.isEmpty()||bounds.size()>256||
       (kind!=MarkupKind::Highlight&&kind!=MarkupKind::Underline)){
        r.error=tr("Vùng đánh dấu hoặc nguồn không hợp lệ.");return r;
    }
    for(const auto& rect:bounds){
        if(!std::isfinite(rect.x())||!std::isfinite(rect.y())||
           !std::isfinite(rect.width())||!std::isfinite(rect.height())||
           rect.left()<0||rect.top()<0||rect.right()>1||rect.bottom()>1||rect.isEmpty()){
            r.error=tr("Vùng chữ không nằm trong trang.");return r;
        }
    }
    EditablePdf e;if(!loadEditable(in,&e,&r))return r;
    if(e.sha!=expectedSource||page<1||page>e.pages.size()){
        r.error=tr("PDF nguồn hoặc trang đã thay đổi.");return r;
    }
    const auto ref=e.pages.at(page-1).toObject().value(QStringLiteral("object")).toString();
    auto d=dictOf(e.objects,ref);double b[4],media[4];
    const auto rotation=resolveRef(e.objects,inheritedKey(e.objects,d,QStringLiteral("/Rotate")));
    if((!rotation.isUndefined()&&!rotation.isNull()&&(!rotation.isDouble()||rotation.toDouble()!=0))||
       !boxOf(e.objects,d,QStringLiteral("/MediaBox"),media)){
        r.error=tr("Chưa hỗ trợ đánh dấu trang xoay hoặc thiếu MediaBox.");return r;
    }
    if(!boxOf(e.objects,d,QStringLiteral("/CropBox"),b))
        for(int i=0;i<4;++i)b[i]=media[i];
    for(int i=0;i<4;++i)if(!std::isfinite(b[i])||b[i]!=media[i]){
        r.error=tr("Chưa hỗ trợ trang có CropBox khác MediaBox.");return r;
    }
    if(b[2]<=b[0]||b[3]<=b[1]){r.error=tr("Kích thước trang không hợp lệ.");return r;}
    QJsonArray quads;QRectF unionRect;
    for(const auto& rect:bounds){
        const double left=b[0]+rect.left()*(b[2]-b[0]),right=b[0]+rect.right()*(b[2]-b[0]);
        const double top=b[3]-rect.top()*(b[3]-b[1]),bottom=b[3]-rect.bottom()*(b[3]-b[1]);
        // Acrobat-compatible quad order: upper-left, upper-right,
        // lower-left, lower-right. PDF origin is bottom-left.
        for(double value:{left,top,right,top,left,bottom,right,bottom})quads.append(value);
        const QRectF area(left,bottom,right-left,top-bottom);
        unionRect=unionRect.isNull()?area:unionRect.united(area);
    }
    QJsonArray annots;
    if(d.contains(QStringLiteral("/Annots"))){
        const auto value=resolveRef(e.objects,d.value(QStringLiteral("/Annots")));
        if(!value.isArray()){r.error=tr("Danh sách chú thích không hợp lệ.");return r;}
        annots=value.toArray();
    }
    const int max=e.meta.value(QStringLiteral("maxobjectid")).toInt(-1);
    if(max<1||max>=2000000000){r.error=tr("Không xác minh được số đối tượng PDF.");return r;}
    const QString markRef=QString::number(max+1)+QStringLiteral(" 0 R");
    const bool highlight=kind==MarkupKind::Highlight;
    const QJsonObject mark{{QStringLiteral("/Type"),QStringLiteral("/Annot")},
        {QStringLiteral("/Subtype"),highlight?QStringLiteral("/Highlight"):QStringLiteral("/Underline")},
        {QStringLiteral("/Rect"),QJsonArray{unionRect.left(),unionRect.top(),unionRect.right(),unionRect.bottom()}},
        {QStringLiteral("/QuadPoints"),quads},
        {QStringLiteral("/C"),highlight?QJsonArray{1.0,0.85,0.0}:QJsonArray{0.05,0.40,0.80}},
        {QStringLiteral("/CA"),highlight?0.5:1.0},{QStringLiteral("/F"),4},{QStringLiteral("/P"),ref}};
    annots.append(markRef);d.insert(QStringLiteral("/Annots"),annots);
    r=updatePdf(in,e,QJsonObject{{QStringLiteral("obj:")+ref,wrapped(d)},{QStringLiteral("obj:")+markRef,wrapped(mark)}},dest);
    if(r.ok)r.warnings<<tr("Chú thích đánh dấu thật; kiểm tra hình thức hiển thị trong trình đọc PDF.");
    return r;
}
TextForm textFormFields(const Input& in){
    TextForm out;EditablePdf e;Result r;
    if(!loadEditable(in,&e,&r)){out.error=r.error;return out;}
    QHash<QString,QString> refs;out.ok=simpleFields(e,&out,&refs);
    if(out.ok)out.sourceSha256=e.sha;
    return out;
}
Result fillTextField(const Input& in,const QString& name,const QString& value,const QString& dest,
                     const QByteArray& expectedSource){
    Result r;
    if(expectedSource.size()!=32){r.error=tr("Hãy đọc lại trường form trước khi lưu.");return r;}
    if(!formText(value)){r.error=tr("Nhập chữ một dòng, tối đa 500 ký tự.");return r;}
    EditablePdf e;if(!loadEditable(in,&e,&r))return r;
    if(e.sha!=expectedSource){r.error=tr("PDF nguồn đã thay đổi. Hãy đọc lại trường form trước khi lưu.");return r;}
    TextForm fields;QHash<QString,QString> refs;
    if(!simpleFields(e,&fields,&refs)){r.error=fields.error;return r;}
    if(!refs.contains(name)){r.error=tr("Không tìm thấy trường.");return r;}
    const auto ref=refs.value(name);auto d=dictOf(e.objects,ref);
    if(value.size()>d.value(QStringLiteral("/MaxLen")).toInt(500)){r.error=tr("Giá trị quá dài.");return r;}
    // Read-only fields are not editable. Do not alter other widget appearances.
    if(d.value(QStringLiteral("/Ff")).toInt()&1){r.error=tr("Trường chỉ đọc.");return r;}
    QJsonObject appearance;
    if(!formAppearance(e,d,value,&appearance,&r.error))return r;
    const int max=e.meta.value(QStringLiteral("maxobjectid")).toInt(-1);
    if(max<1||max>=2000000000){r.error=tr("Không xác minh được số đối tượng.");return r;}
    const auto apRef=QString::number(max+1)+QStringLiteral(" 0 R");
    d.insert(QStringLiteral("/V"),QStringLiteral("u:")+value);
    d.insert(QStringLiteral("/AP"),QJsonObject{{QStringLiteral("/N"),apRef}});
    // A reader must use the explicit Unicode appearance rather than regenerate
    // it with the old, potentially Latin-only default font.
    if(e.form.value(QStringLiteral("/NeedAppearances")).toBool()){
        for(const auto& other:refs){
            if(other==ref)continue;
            const auto widget=dictOf(e.objects,other);
            if(!pdfString(widget.value(QStringLiteral("/V"))).isEmpty()&&
               !resolveRef(e.objects,widget.value(QStringLiteral("/AP"))).toObject().contains(QStringLiteral("/N"))){
                r.error=tr("Trường khác cần tạo hình hiển thị; chưa hỗ trợ form này.");return r;
            }
        }
    }
    e.form.insert(QStringLiteral("/NeedAppearances"),false);
    QJsonObject updates{{QStringLiteral("obj:")+ref,wrapped(d)},{QStringLiteral("obj:")+apRef,appearance}};
    if(e.formRef.isEmpty()){e.catalog.insert(QStringLiteral("/AcroForm"),e.form);updates.insert(QStringLiteral("obj:")+e.catalogRef,wrapped(e.catalog));}
    else updates.insert(QStringLiteral("obj:")+e.formRef,wrapped(e.form));
    r=updatePdf(in,e,updates,dest,false);
    if(r.ok)r.warnings<<tr("Giá trị trường lưu Unicode; hình hiển thị chữ dạng vector. Kiểm tra bố cục trước khi gửi hoặc in.");
    return r;
}

QString suggestOutputPath(const QString& sourcePath, const QString& label) {
    const QFileInfo fi(sourcePath);
    const QString name = label.isEmpty() ? QStringLiteral("Dũng Office") : label;
    const QString base = fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral(" - ") + name;
    QString cand = base + QStringLiteral(".pdf");
    for (int n = 2; QFileInfo::exists(cand); ++n) cand = base + QStringLiteral(" (%1).pdf").arg(n);
    return cand;
}

bool isAsciiText(const QString& s) {
    for (QChar c : s)
        if (c.unicode() < 32 || c.unicode() > 126) return false;
    return true;
}

}  // namespace dungpdf
