// SPDX-License-Identifier: MPL-2.0
// Kiểm thử thư viện mẫu: cài gói mới phải THAY HẲN gói cũ cùng mã, không để lại mẫu cũ, không đụng tệp ngoài.
#include "templates/TemplateLibrary.h"
#include "tools/filetools/ZipLite.h"

#include <QCoreApplication>
#include <QDir>
#include <QSet>
#include <QFileInfo>
#include <QFile>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cstdio>
#ifndef Q_OS_WIN
#include <sys/stat.h>
#include <unistd.h>
#endif

static int g_fail = 0;
#define CHECK(c, what) do { const bool ok_ = (c); std::printf("[%s]  %s\n", ok_ ? "ĐẠT" : "LỖI", what); if (!ok_) ++g_fail; } while (0)

static void write(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(data);
}

// Tạo gói giả: manifest + danh mục CSV (có BOM, một trường đặt trong ngoặc kép có dấu phẩy) + các tệp mẫu
static QString makePack(const QString& base, const QString& folder, const QString& version, const QStringList& files) {
    const QString root = base + QLatin1Char('/') + folder;
    write(root + QStringLiteral("/manifest.json"),
          QByteArray("{\"id\":\"thu-vien-bieu-mau\",\"name\":\"Thu vien thu nghiem\",\"version\":\"") + version.toUtf8() + "\"}");
    QByteArray csv("\xEF\xBB\xBF" "Duong_dan,Tinh_trang,Nguon_goc,URL,Dinh_dang\r\n");
    for (const QString& f : files) {
        write(root + QLatin1Char('/') + f, "noi dung " + f.toUtf8());
        csv += f.toUtf8() + ",\"Mẫu, tham khảo\",Thử,,DOCX\r\n";
    }
    write(root + QStringLiteral("/00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv"), csv);
    write(root + QStringLiteral("/00_HUONG_DAN_VA_DANH_MUC/NGUON_THAM_KHAO_CHINH_THUC.csv"),
          "Nhom,Van_ban_nguon,URL,Huong_dan\r\nVan thu,\"ND 30/2020\",https://example.org/,Tra cuu\r\n");
    return root;
}

// Tiny stored ZIP fixture writer: no external archiver or Python dependency.
static QByteArray storedZip(const QList<QPair<QByteArray,QByteArray>>& entries,bool corrupt=false){
    auto u16=[](QByteArray& b,quint16 n){b.append(char(n&255));b.append(char(n>>8));};
    auto u32=[&](QByteArray& b,quint32 n){u16(b,quint16(n));u16(b,quint16(n>>16));};
    QByteArray data,central;
    for(const auto& entry:entries){
        const auto& name=entry.first;const auto& bytes=entry.second;
        const quint32 offset=quint32(data.size()),size=quint32(bytes.size());
        const quint32 crc=ft::zipCrc32(bytes)^(corrupt?1u:0u);
        u32(data,0x04034b50);u16(data,20);u16(data,0x0800);u16(data,0);u16(data,0);u16(data,0);
        u32(data,crc);u32(data,size);u32(data,size);u16(data,quint16(name.size()));u16(data,0);
        data+=name;data+=bytes;
        u32(central,0x02014b50);u16(central,20);u16(central,20);u16(central,0x0800);u16(central,0);
        u16(central,0);u16(central,0);u32(central,crc);u32(central,size);u32(central,size);
        u16(central,quint16(name.size()));u16(central,0);u16(central,0);u16(central,0);u16(central,0);
        u32(central,0);u32(central,offset);central+=name;
    }
    const quint32 offset=quint32(data.size());data+=central;
    u32(data,0x06054b50);u16(data,0);u16(data,0);u16(data,quint16(entries.size()));u16(data,quint16(entries.size()));
    u32(data,quint32(central.size()));u32(data,offset);u16(data,0);
    return data;
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("DungOfficeTest"));
    QStandardPaths::setTestModeEnabled(true);
    QDir(tpl::installedRoot()).removeRecursively(); // sạch trước khi thử
    QTemporaryDir tmp;
    const QString sub = QStringLiteral("01_Doanh_nghiep/");

    const QString v1 = makePack(tmp.path(), QStringLiteral("THU_VIEN_2025"), QStringLiteral("2025.1"),
                                {sub + QStringLiteral("001_Mẫu cũ A.docx"), sub + QStringLiteral("002_Mẫu bị thay thế.docx")});
    CHECK(tpl::installed().valid == false, "ban đầu chưa có gói");
    auto r1 = tpl::installFromDir(v1);
    CHECK(tpl::isProtectedPath(r1.info.root+"/01_Doanh_nghiep/001_Mẫu cũ A.docx"),"Installed original protected");
    CHECK(tpl::isProtectedPath(r1.info.root+"/new/sub/file.docx"),"New file inside template tree protected");
    CHECK(!tpl::isProtectedPath(tmp.filePath("ordinary.docx")),"Ordinary document save allowed");
    CHECK(!tpl::isProtectedPath(tpl::installedRoot()+"-outside/file.docx"),"Sibling folder is not library");
    CHECK(!tpl::listedTemplatePath(tpl::installed(),sub+QStringLiteral("001_Mẫu cũ A.docx")).isEmpty(),"Resolve listed template without creating user file");
    CHECK(tpl::listedTemplatePath(tpl::installed(),QStringLiteral("../outside.docx")).isEmpty(),"Reject invalid template selection");
    CHECK(r1.ok && !r1.replaced && r1.info.version == QStringLiteral("2025.1"), "cài gói v2025.1");
    CHECK(tpl::entries(tpl::installed()).size() == 2, "danh mục đọc đúng 2 mẫu (CSV có BOM, ngoặc kép)");
    CHECK(tpl::entries(tpl::installed()).first().status == QStringLiteral("Mẫu, tham khảo"), "trường CSV có dấu phẩy đọc đúng");
    CHECK(tpl::sources(tpl::installed()).size() == 1, "đọc danh sách nguồn chính thức");

    const QString v2 = makePack(tmp.path(), QStringLiteral("THU_VIEN_2026"), QStringLiteral("2026.1"),
                                {sub + QStringLiteral("001_Mẫu cũ A.docx"), sub + QStringLiteral("003_Mẫu mới.docx")});
    auto r2 = tpl::installFromDir(v2);
    CHECK(r2.ok && r2.replaced && r2.info.version == QStringLiteral("2026.1"), "cài gói v2026.1 thay gói cũ");
    const QString inst = tpl::installed().root;
    CHECK(!QFile::exists(inst + QLatin1Char('/') + sub + QStringLiteral("002_Mẫu bị thay thế.docx")), "mẫu bị thay thế đã biến mất");
    CHECK(QFile::exists(inst + QLatin1Char('/') + sub + QStringLiteral("003_Mẫu mới.docx")), "mẫu mới có mặt");
    CHECK(tpl::entries(tpl::installed()).size() == 2, "danh mục chỉ còn 2 mẫu của gói mới");
    QDir top(tpl::installedRoot());
    CHECK(top.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden).size() == 1, "không còn thư mục tạm/bản cũ");

    CHECK(!tpl::installFromDir(v2,false,"kho-luat-offline").ok && tpl::installed().version=="2026.1","Directory import rejects wrong library ID");
    auto r3 = tpl::installFromDir(v1);
    CHECK(!r3.ok && r3.needConfirm, "cài gói cũ hơn bị chặn, hỏi xác nhận");
    CHECK(tpl::installed().version == QStringLiteral("2026.1"), "gói đang cài vẫn là v2026.1 sau khi từ chối bản cũ");
    auto r4 = tpl::installFromDir(v1, true);
    CHECK(r4.ok && tpl::installed().version == QStringLiteral("2025.1"), "đồng ý hạ cấp thì thay được");
    // bản làm việc: không ghi đè, mẫu gốc không đổi
    const QString src = tpl::installed().root + QLatin1Char('/') + sub + QStringLiteral("001_Mẫu cũ A.docx");
    const QString dst = tmp.path() + QStringLiteral("/ban-lam-viec.docx");
    QString err;
    CHECK(tpl::makeWorkingCopy(src, dst, &err) && QFile::exists(dst), "tạo bản làm việc từ mẫu");
    CHECK(!tpl::makeWorkingCopy(src, dst, &err), "không ghi đè bản làm việc đã có");
    // thư mục không phải gói
    QTemporaryDir empty;
    CHECK(!tpl::installFromDir(empty.path()).ok, "thư mục không phải gói bị từ chối");
    CHECK(tpl::installed().version == QStringLiteral("2025.1"), "gói hiện tại giữ nguyên khi cài thất bại");
    CHECK(tpl::compareVersion("2026.10", "2026.9") > 0, "so sánh phiên bản theo số, không theo chuỗi");
    const auto invalid=makePack(tmp.path(),QStringLiteral("invalid"),QStringLiteral("2027.1"),{sub+QStringLiteral("Mẫu.docx")});
    write(invalid+QStringLiteral("/manifest.json"),"{\"id\":\"../escape\",\"version\":\"2027.1\"}");
    CHECK(!tpl::readInfo(invalid).valid&&!tpl::installFromDir(invalid).ok,"mã gói thoát thư mục bị từ chối");
    CHECK(!tpl::installed(QStringLiteral("../escape")).valid,"không đọc gói ngoài thư mục mẫu");
    write(invalid+QStringLiteral("/manifest.json"),"{\"id\":\"thu-vien-bieu-mau\",\"version\":\"2027.1\"}");
    write(invalid+QStringLiteral("/00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv"),"Duong_dan,Tinh_trang,Nguon_goc,URL,Dinh_dang\n../ban-lam-viec.docx,,,,DOCX\n");
    CHECK(!tpl::installFromDir(invalid).ok,"đường dẫn danh mục thoát thư mục bị từ chối");
    CHECK(tpl::installed().version=="2025.1"&&QFile::exists(dst),"gói đang cài và tài liệu làm việc giữ nguyên");
    CHECK(!tpl::installFromDir(tpl::installed().root).ok,"không tự cài đè từ gói đang cài");
    auto invalidInfo=tpl::installed();invalidInfo.valid=false;
    CHECK(tpl::entries(invalidInfo).isEmpty(),"invalid library cannot enumerate templates");
    CHECK(!tpl::makeWorkingCopy(tmp.path(),tmp.filePath("directory-copy.docx"),nullptr),"reject directory as working copy source");
#ifndef Q_OS_WIN
    {
        const auto special=makePack(tmp.path(),"special","2027.1",{sub+QStringLiteral("Mẫu.docx")});
        const auto manifest=special+QStringLiteral("/manifest.json");
        QFile::remove(manifest);
        const bool fifo=::mkfifo(QFile::encodeName(manifest).constData(),0600)==0;
        CHECK(fifo&&!tpl::readInfo(special).valid&&!tpl::installFromDir(special).ok,"reject manifest FIFO without opening it");
        QFile::remove(manifest);
        write(manifest,"{\"id\":\"thu-vien-bieu-mau\",\"version\":\"2027.1\"}");
        const auto catalogue=special+QStringLiteral("/00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv");
        QFile::remove(catalogue);
        const bool csvFifo=::mkfifo(QFile::encodeName(catalogue).constData(),0600)==0;
        CHECK(csvFifo&&!tpl::readInfo(special).valid,"reject catalogue FIFO");
        QFile::remove(catalogue);
        const auto link=tmp.filePath("root-link");
        const bool linked=::symlink(QFile::encodeName(v2).constData(),QFile::encodeName(link).constData())==0;
        CHECK(linked&&!tpl::readInfo(link).valid&&!tpl::installFromDir(link).ok,"reject symlink package root");
        QFile::remove(link);
        CHECK(tpl::installed().version=="2025.1"&&QFile::exists(dst),"installed package and working file preserved");
    }
#endif
    {
        const QByteArray cat="00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv";
        const QByteArray name=QStringLiteral("01_Doanh_nghiep/Mẫu ZIP.docx").toUtf8();
        const QList<QPair<QByteArray,QByteArray>> goodZip={
            {"manifest.json","{\"id\":\"thu-vien-bieu-mau\",\"name\":\"ZIP test\",\"version\":\"2027.1\"}"},
            {cat,QByteArray("\xEF\xBB\xBF" "Duong_dan,Tinh_trang,Nguon_goc,URL,Dinh_dang\n")+name+",,,,DOCX\n"},
            {name,"test template bytes"}};
        const auto zipPath=tmp.filePath("synthetic.zip");
        auto bad=goodZip;bad.append(QPair<QByteArray,QByteArray>{"../outside.txt","x"});write(zipPath,storedZip(bad));
        CHECK(!tpl::installFromZip(zipPath).ok&&tpl::installed().version=="2025.1","ZIP traversal rejected before installing");
        bad=goodZip;bad.append(QPair<QByteArray,QByteArray>{"MANIFEST.JSON","x"});write(zipPath,storedZip(bad));
        CHECK(!tpl::installFromZip(zipPath).ok&&tpl::installed().version=="2025.1","case-fold duplicate ZIP entries rejected");
        bad=goodZip;bad.append(QPair<QByteArray,QByteArray>{"C:/outside.txt","x"});write(zipPath,storedZip(bad));
        CHECK(!tpl::installFromZip(zipPath).ok&&tpl::installed().version=="2025.1","ZIP absolute drive path rejected");
        write(zipPath,storedZip(goodZip,true));
        CHECK(!tpl::installFromZip(zipPath).ok&&tpl::installed().version=="2025.1","ZIP CRC mismatch rejected");
        write(zipPath,storedZip(goodZip));
        CHECK(tpl::installFromZip(zipPath).ok&&tpl::installed().version=="2027.1"&&tpl::entries(tpl::installed()).size()==1,
              "valid ZIP with UTF-8 BOM and Vietnamese template path installs");
        CHECK(QFile::exists(dst),"ZIP updates do not affect user's working copy");
        const QByteArray vendorName = "Nhap_hang.xlsx";
        const QList<QPair<QByteArray,QByteArray>> vendorZip = {
            {"manifest.json","{\"id\":\"mau-nhap-kiotviet\",\"name\":\"Synthetic vendor fixture\",\"version\":\"1.0\"}"},
            {cat,QByteArray("Duong_dan,Tinh_trang,Nguon_goc,URL,Dinh_dang\n")+vendorName+",Fixture,,,XLSX\n"},
            {vendorName,"synthetic bytes for library test only"}};
        write(zipPath,storedZip(vendorZip));
        CHECK(!tpl::installFromZip(zipPath,false,"mau-nhap-misa-amis").ok && !tpl::installed("mau-nhap-kiotviet").valid,"Reject vendor ZIP in wrong target");
        CHECK(tpl::installFromZip(zipPath,false,"mau-nhap-kiotviet").ok,"Install vendor ZIP into separate library");
        const auto vendor=tpl::installed("mau-nhap-kiotviet");
        CHECK(vendor.valid && tpl::entries(vendor).size()==1 && tpl::entries(vendor).first().format=="XLSX" && tpl::installed().version=="2027.1","Vendor package does not replace general templates");
        if (vendor.valid && !vendor.root.isEmpty()) {
            CHECK(tpl::listedTemplatePath(vendor,QString::fromUtf8(vendorName)).isEmpty(),"Vendor direct open requires provenance metadata");
            const QByteArray fixture="synthetic bytes for library test only";
            const auto hash=QCryptographicHash::hash(fixture,QCryptographicHash::Sha256).toHex();
            write(vendor.root+"/"+QString::fromUtf8(cat),QByteArray("Duong_dan,Tinh_trang,Nguon_goc,URL,Dinh_dang\n")+vendorName+",Fixture,KiotViet,https://www.kiotviet.vn/test,XLSX\n");
            write(vendor.root+"/sources.json",QByteArray("[{\"path\":\"")+vendorName+"\",\"source_url\":\"https://www.kiotviet.vn/test\",\"product_version\":\"synthetic-test\",\"sha256\":\""+hash+"\"}]");
            CHECK(!tpl::listedTemplatePath(vendor,QString::fromUtf8(vendorName)).isEmpty(),"Vendor direct open validates listed source and hash");
            write(vendor.root+"/"+QString::fromUtf8(vendorName),"changed");
            CHECK(tpl::listedTemplatePath(vendor,QString::fromUtf8(vendorName)).isEmpty(),"Vendor direct open rejects changed workbook");
            write(vendor.root+"/manifest.json","{\"id\":\"mau-nhap-misa-amis\",\"version\":\"1.0\"}");
            CHECK(!tpl::installed("mau-nhap-kiotviet").valid,"Reject installed package with mismatched manifest identity");
            QDir(vendor.root).removeRecursively();
        }
    }
    // Isolated law package: PDF-only, explicit source, never replaces normal templates.
    {
        const auto path=tmp.filePath("law.zip");
        const QByteArray cat="00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv";
        const QByteArray fixture="%PDF-1.4\nsynthetic header fixture only\n";
        const auto digest=QCryptographicHash::hash(fixture,QCryptographicHash::Sha256).toHex();
        const QList<QPair<QByteArray,QByteArray>> law={
            {"manifest.json","{\"id\":\"kho-luat-offline\",\"version\":\"1.0\"}"},
            {cat,"Duong_dan,Tinh_trang,Nguon_goc,URL,Dinh_dang\n30-2020.pdf,Ban goc; chua xac minh hieu luc,Van thu,https://vanban.chinhphu.vn/?docid=199378,PDF\n"},
            {"30-2020.pdf",fixture},
            {"sources.json",QByteArray("[{\"path\":\"30-2020.pdf\",\"source_page\":\"https://vanban.chinhphu.vn/?docid=199378\",\"download_url\":\"https://datafiles.chinhphu.vn/test.pdf\",\"sha256\":\"")+digest+"\"}]"}};
        write(path,storedZip(law));
        CHECK(!tpl::installFromZip(path,false,"thu-vien-bieu-mau").ok,"Law ZIP cannot replace office templates");
        CHECK(tpl::installFromZip(path,false,"kho-luat-offline").ok,"Install separate offline law ZIP");
        const auto old=tpl::installed("kho-luat-offline");
        CHECK(old.valid&&tpl::entries(old).size()==1&&tpl::installed().version=="2027.1","Law pack isolated from general templates");
        auto wrong=law;wrong[2].second="not a PDF";write(path,storedZip(wrong));
        CHECK(!tpl::installFromZip(path,false,"kho-luat-offline").ok&&tpl::installed("kho-luat-offline").valid,"Reject non-PDF and preserve previous package");
        wrong=law;wrong[1].second.replace("https://vanban.chinhphu.vn","https://example.org");write(path,storedZip(wrong));
        CHECK(!tpl::installFromZip(path,false,"kho-luat-offline").ok,"Reject non-government source");
        wrong=law;wrong[2].second="%PDF-1.4\nmodified bytes, valid ZIP CRC\n";write(path,storedZip(wrong));
        CHECK(!tpl::installFromZip(path,false,"kho-luat-offline").ok,"Reject PDF with modified bytes despite valid ZIP CRC");
        wrong=law;wrong.removeLast();write(path,storedZip(wrong));
        CHECK(!tpl::installFromZip(path,false,"kho-luat-offline").ok,"Reject law ZIP without provenance");
        QFile preserved(QDir(old.root).filePath("30-2020.pdf"));
        CHECK(old.valid&&preserved.open(QIODevice::ReadOnly)&&preserved.readAll()==fixture,"Rejected updates preserve installed original");
        preserved.close();
        if(old.valid&&!old.root.isEmpty())QDir(old.root).removeRecursively();
    }
    // Gói thật (tệp .zip do CI tạo từ thư mục templates/): kiểm tra bộ đọc ZIP tích hợp.
    const QString zip = qEnvironmentVariable("DUNG_TEST_ZIP");
    if (!zip.isEmpty()) {
        auto rz = tpl::installFromZip(zip, true);
        std::printf("       %s\n", rz.message.toUtf8().constData());
        CHECK(rz.ok, "cài gói mẫu thật từ tệp .zip");
        CHECK(tpl::compareVersion(tpl::installed().version, QStringLiteral("2026.2")) >= 0, "gói thật phiên bản 2026.2 trở lên");
        CHECK(tpl::sources(tpl::installed()).size() >= 35, "kho nguồn luật mở rộng");
        int pptCount=0; QSet<QString> studentDecks;
        for(const auto& e:tpl::entries(tpl::installed()))if(e.format==QStringLiteral("PPTX")){
            ++pptCount;studentDecks.insert(QFileInfo(e.relPath).fileName());
        }
        CHECK(pptCount>=5 && studentDecks.contains(QStringLiteral("05_Infographic_so_do_timeline.pptx")) && studentDecks.contains(QStringLiteral("03_Thuyet_trinh_nhom_sinh_vien.pptx")) &&
              studentDecks.contains(QStringLiteral("04_Bao_ve_do_an_khoa_luan.pptx")), "student presentation templates bundled and listed");
        int excelCount = 0;
        for (const auto& e : tpl::entries(tpl::installed())) if (e.format == QStringLiteral("XLSX")) ++excelCount;
        CHECK(excelCount >= 12, "có ít nhất 12 mẫu Excel");
        CHECK(tpl::entries(tpl::installed()).size() >= 150, "gói thật liệt kê từ 150 mẫu trở lên (đủ tệp, tên tiếng Việt)");
    }
    // Real optional law package, not the synthetic regression fixture above.
    const QString lawZip=qEnvironmentVariable("DUNG_TEST_LAW_ZIP");
    if(!lawZip.isEmpty()){
        const auto generalBefore=tpl::installed();
        const auto result=tpl::installFromZip(lawZip,false,"kho-luat-offline");
        CHECK(result.ok,"Install actual downloaded government PDF package");
        const auto law=tpl::installed("kho-luat-offline");
        const auto entries=tpl::entries(law);
        CHECK(law.valid&&entries.size()>=8,"Real law catalogue includes at least eight documents");
        CHECK(tpl::installed().version==generalBefore.version&&tpl::installed().count==generalBefore.count,"Real law install preserves general library");
        if(law.valid){
            QFile metadata(QDir(law.root).filePath("sources.json"));
            const bool opened=metadata.open(QIODevice::ReadOnly);
            CHECK(opened,"Read downloaded PDF provenance");
            const auto provenance=QJsonDocument::fromJson(metadata.readAll()).array();
            CHECK(provenance.size()==entries.size(),"Every actual PDF has a provenance record");
            QHash<QString,QString> hashes;
            for(const auto& v:provenance){
                const auto o=v.toObject();
                hashes.insert(o.value("path").toString(),o.value("sha256").toString());
            }
            for(const auto& e:entries){
                QFile pdf(QDir(law.root).filePath(e.relPath));
                QCryptographicHash digest(QCryptographicHash::Sha256);
                const bool valid=pdf.open(QIODevice::ReadOnly)&&digest.addData(&pdf)
                    && !hashes.value(e.relPath).isEmpty() && digest.result().toHex()==hashes.value(e.relPath).toLatin1();
                CHECK(valid,"Installed PDF bytes match download SHA-256");
            }
        }
    }
    std::printf("\nĐã chạy xong, %d lỗi\n", g_fail);
    return g_fail ? 1 : 0;
}
