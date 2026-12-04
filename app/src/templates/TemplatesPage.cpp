// SPDX-License-Identifier: MPL-2.0
#include "TemplatesPage.h"

#include "TemplateLibrary.h"

#include <QDesktopServices>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace {
QString prettyName(QString s) {
    s.remove(QRegularExpression(QStringLiteral("^\\d+[_ ]*")));      // bỏ số thứ tự đầu
    s.remove(QRegularExpression(QStringLiteral("\\.(docx|xlsx|pptx)$"), QRegularExpression::CaseInsensitiveOption));
    s.replace(QLatin1Char('_'), QLatin1Char(' '));
    return s.trimmed();
}
}  // namespace

TemplatesPage::TemplatesPage(QWidget* parent) : QWidget(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 20, 24, 16);
    auto* title = new QLabel(tr("Thư viện mẫu"), this);
    title->setStyleSheet(QStringLiteral("font-size:22px;font-weight:700;color:#1C2940;"));
    v->addWidget(title);
    m_library=new QComboBox(this);
    m_library->setObjectName(QStringLiteral("TemplateLibraryPicker"));
    m_library->addItem(tr("Biểu mẫu chung"),QStringLiteral("thu-vien-bieu-mau"));
    m_library->addItem(tr("MISA AMIS"),QStringLiteral("mau-nhap-misa-amis"));
    m_library->addItem(tr("MISA SME"),QStringLiteral("mau-nhap-misa-sme"));
    m_library->addItem(tr("KiotViet"),QStringLiteral("mau-nhap-kiotviet"));
    v->addWidget(m_library);
    auto* warn = m_notice = new QLabel(tr("<b>Lưu ý:</b> đây là mẫu soạn thảo tham khảo, không phải bản gốc do cơ quan nhà nước công bố. "
                               "Biểu mẫu và quy định có thể thay đổi theo thời gian. Trước khi nộp hồ sơ, hãy kiểm tra mẫu hiện hành tại "
                               "<a href='https://csdl.dichvucong.gov.vn/'>Cơ sở dữ liệu thủ tục hành chính</a> "
                               "hoặc website chính thức của cơ quan tiếp nhận/trường. Xem thêm nút Nguồn chính thức."), this);
    m_generalNotice=warn->text();
    warn->setWordWrap(true);warn->setOpenExternalLinks(true);warn->setTextFormat(Qt::RichText);
    warn->setStyleSheet(QStringLiteral("background:#FFF7E6;color:#7A5B00;border:1px solid #F0DDAD;border-radius:8px;padding:8px 12px;"));
    v->addWidget(warn);
    m_info = new QLabel(this);
    m_info->setTextFormat(Qt::PlainText);
    m_info->setStyleSheet(QStringLiteral("color:#697992;"));
    v->addWidget(m_info);

    auto* row = new QHBoxLayout;
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(tr("Tìm mẫu: hợp đồng, đơn xin nghỉ, biên bản…"));
    auto* use = m_open = new QPushButton(tr("Mở mẫu"), this);
    use->setObjectName(QStringLiteral("LibraryOpenTemplate"));use->setEnabled(false);
    use->setStyleSheet(QStringLiteral("QPushButton{background:#275DD6;color:white;border:0;border-radius:8px;padding:8px 14px;font-weight:700;}"));
    auto* src = new QPushButton(tr("Nguồn chính thức"), this);
    auto* inst = new QPushButton(tr("Cài / cập nhật gói mẫu…"), this);
    row->addWidget(m_search, 1);
    row->addWidget(use);
    row->addWidget(src);
    row->addWidget(inst);
    v->addLayout(row);

    m_tree = new QTreeWidget(this);
    m_tree->setColumnCount(3);
    m_tree->setHeaderLabels({tr("Mẫu"), tr("Định dạng"), tr("Tình trạng")});
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->setUniformRowHeights(true);
    v->addWidget(m_tree, 1);

    connect(m_library,&QComboBox::currentIndexChanged,this,[this]{m_search->clear();reload();});
    connect(m_tree,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* item,QTreeWidgetItem*){
        m_open->setEnabled(item&&!item->data(0,Qt::UserRole).toString().isEmpty());
    });
    connect(m_search, &QLineEdit::textChanged, this, [this] { applyFilter(); });
    connect(use, &QPushButton::clicked, this, [this] { useSelected(); });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this] { useSelected(); });
    connect(src, &QPushButton::clicked, this, [this] { showSources(); });
    connect(inst, &QPushButton::clicked, this, [this] { installPackage(); });
    reload();
}

QString TemplatesPage::libraryId() const {return m_library->currentData().toString();}

void TemplatesPage::reload() {
    m_tree->clear();m_open->setEnabled(false);
    const auto id=libraryId();
    const bool general=id==QLatin1String("thu-vien-bieu-mau");
    m_notice->setText(general?m_generalNotice:tr("Mở file XLSX đã cài để điền trực tiếp; Ctrl+S lần đầu sẽ hỏi Lưu thành. Chỉ dùng mẫu đúng phiên bản nhà cung cấp. Chưa xác nhận nhập thành công vào phần mềm đích."));
    const tpl::LibInfo lib = tpl::installed(id);
    if (!lib.valid) {
        m_root.clear();
        m_info->setText(general?tr("Chưa cài kho biểu mẫu tùy chọn. Tải gói thu-vien-bieu-mau.zip riêng, rồi bấm \"Cài / cập nhật gói mẫu…\" để nhập. Word, Excel, PowerPoint và PDF vẫn hoạt động."):
            tr("Chưa có file mẫu gốc %1 đã cài. Xem Nguồn chính thức để lấy đúng workbook nhập khẩu, sau đó cài gói %2.zip.").arg(m_library->currentText(),id));
        return;
    }
    m_root = lib.root;
    const QList<tpl::Entry> list = tpl::entries(lib);
    m_info->setText(tr("Gói: %1  •  phiên bản %2  •  %3 mẫu").arg(lib.name, lib.version).arg(list.size()));
    QHash<QString, QTreeWidgetItem*> dirs;
    for (const tpl::Entry& e : list) {
        const QStringList parts = e.relPath.split(QLatin1Char('/'));
        QTreeWidgetItem* parent = nullptr;
        QString key;
        for (int i = 0; i < parts.size() - 1; ++i) {
            key += parts[i] + QLatin1Char('/');
            QTreeWidgetItem*& d = dirs[key];
            if (!d) {
                d = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_tree);
                d->setText(0, prettyName(parts[i]));
                QFont f = d->font(0);
                f.setBold(true);
                d->setFont(0, f);
            }
            parent = d;
        }
        auto* it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_tree);
        it->setText(0, prettyName(parts.last()));
        it->setText(1, e.format);
        it->setText(2, e.status);
        it->setData(0, Qt::UserRole, e.relPath);
    }
    // Thư mục kỹ thuật 00_ (hướng dẫn) không cần hiện nếu rỗng; mở sẵn cấp đầu.
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) m_tree->topLevelItem(i)->setExpanded(true);
}

static bool filterItem(QTreeWidgetItem* it, const QString& q) {
    bool any = false;
    for (int i = 0; i < it->childCount(); ++i) any = filterItem(it->child(i), q) || any;
    const bool leaf = it->childCount() == 0;
    const bool match = q.isEmpty() || it->text(0).toLower().contains(q);
    it->setHidden(leaf ? !match : !(any || match));
    if (!q.isEmpty() && (any)) it->setExpanded(true);
    return leaf ? match : (any || match);
}

void TemplatesPage::applyFilter() {
    const QString q = m_search->text().trimmed().toLower();
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) filterItem(m_tree->topLevelItem(i), q);
}

void TemplatesPage::useSelected() {
    auto* it = m_tree->currentItem();
    if (!it || it->data(0, Qt::UserRole).toString().isEmpty()) {
        QMessageBox::information(this, tr("Thư viện mẫu"), tr("Hãy chọn một mẫu (không phải tên thư mục)."));
        return;
    }
    const QString rel = it->data(0, Qt::UserRole).toString();
    const auto current=tpl::installed(libraryId());
    const auto src=current.root==m_root?tpl::listedTemplatePath(current,rel):QString();
    if(src.isEmpty()){
        QMessageBox::warning(this,tr("Thư viện mẫu"),tr("Gói mẫu đã thay đổi hoặc tệp không còn hợp lệ. Hãy chọn lại mẫu."));reload();return;
    }
    emit openPath(src); // Open working document now; save later.

}

void TemplatesPage::installPackage() {
    const auto selectedId=libraryId();
    QMessageBox ask(this);
    ask.setWindowTitle(tr("Cài / cập nhật gói mẫu: %1").arg(m_library->currentText()));
    ask.setText(tr("Gói mới sẽ THAY HẲN gói mẫu cũ cùng loại (bản cũ bị xoá để không dùng nhầm mẫu đã hết hiệu lực).\n"
                   "Các tài liệu bạn đã tạo từ mẫu không bị ảnh hưởng.\n\nChọn nguồn gói mẫu:"));
    auto* zipBtn = ask.addButton(tr("Tệp .zip…"), QMessageBox::AcceptRole);
    auto* dirBtn = ask.addButton(tr("Thư mục…"), QMessageBox::AcceptRole);
    ask.addButton(tr("Huỷ"), QMessageBox::RejectRole);
    ask.exec();
    tpl::InstallResult r;
    auto run = [&](bool allowOlder) {
        const auto id=selectedId;
        if (ask.clickedButton() == zipBtn) return tpl::installFromZip(m_pending, allowOlder, id);
        return tpl::installFromDir(m_pending, allowOlder, id);
    };
    if (ask.clickedButton() == zipBtn) {
        m_pending = QFileDialog::getOpenFileName(this, tr("Chọn gói mẫu (.zip)"), QString(), tr("Gói mẫu (*.zip)"));
    } else if (ask.clickedButton() == dirBtn) {
        m_pending = QFileDialog::getExistingDirectory(this, tr("Chọn thư mục gói mẫu"));
    } else {
        return;
    }
    if (m_pending.isEmpty()) return;
    r = run(false);
    if (r.needConfirm) {
        if (QMessageBox::question(this, tr("Gói cũ hơn"), r.message + tr("\n\nVẫn thay bằng gói cũ hơn?")) != QMessageBox::Yes) return;
        r = run(true);
    }
    QMessageBox::information(this, tr("Thư viện mẫu"), r.message);
    if (r.ok) reload();
}

void TemplatesPage::showSources() {
    const auto id=libraryId();
    if(id!=QLatin1String("thu-vien-bieu-mau")){
        const QString url=id==QLatin1String("mau-nhap-misa-amis")?
            QStringLiteral("https://helpact.misa.vn/kb/cac-cau-hoi-thuong-gap-khi-xuat-khau-nhap-khau-du-lieu-excel/"):
            id==QLatin1String("mau-nhap-misa-sme")?
            QStringLiteral("https://helpsme.misa.vn/2026/kb/lam-the-nao-de-nhap-khau-cac-danh-muc-so-du-chung-tu-tu-file-excel-vao-phan-mem/"):
            QStringLiteral("https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/huong-dan-nhap-hang/tao-phieu-nhap-hang/");
        if(!QDesktopServices::openUrl(QUrl(url)))QMessageBox::information(this,tr("Nguồn chính thức"),url);
        return;
    }
    const tpl::LibInfo lib = tpl::installed(id);
    QString html = tr("<h3>Nguồn chính thức</h3><p>Luôn đối chiếu với bản đang được cơ quan công bố.</p><ul>");
    for (const tpl::Source& s : tpl::sources(lib)){
        const QUrl url(s.url,QUrl::StrictMode);
        const bool allowed=url.isValid()&&!url.host().isEmpty()&&url.userInfo().isEmpty()&&
            (url.scheme()==QLatin1String("https")||url.scheme()==QLatin1String("http"));
        const auto link=allowed?QStringLiteral("<a href=\"%1\">%2</a>").arg(url.toString(QUrl::FullyEncoded).toHtmlEscaped(),s.url.toHtmlEscaped()):
            s.url.toHtmlEscaped();
        html += QStringLiteral("<li><b>%1</b> — %2<br>%3<br><i>%4</i></li>")
                    .arg(s.group.toHtmlEscaped(),s.document.toHtmlEscaped(),link,s.guide.toHtmlEscaped());
    }
    html += QStringLiteral("</ul>");
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Nguồn chính thức"));
    dlg.resize(720, 520);
    auto* v = new QVBoxLayout(&dlg);
    auto* tb = new QTextBrowser(&dlg);
    tb->setOpenExternalLinks(true);
    tb->setHtml(html);
    v->addWidget(tb);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(bb);
    dlg.exec();
}
