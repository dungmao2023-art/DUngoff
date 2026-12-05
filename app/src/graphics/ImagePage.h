// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "ImagePixels.h"
#include <QWidget>
#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QImageReader>
#include <QImageWriter>
#include <QSaveFile>
#include <QTemporaryDir>
#include <filesystem>
#include <QFileInfo>
#include <QFile>
#include <QProgressBar>
#include <QThread>
#include <atomic>
#include <memory>
#include <QDir>
#include <QTransform>
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QFontMetricsF>
#include <QColorDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPixmap>
#include <QMessageBox>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimer>
#include <QResizeEvent>
#include <QVector>
#include <functional>

namespace dung::graphics {
struct Watermark {
    QString text;
    QImage logo;
    QColor color=Qt::white;
    int opacity=65,scale=5,position=8; // percent of short edge; 3x3 anchor grid
    bool valid()const{return (logo.isNull()||(logo.width()<=1024&&logo.height()<=1024))&&text.size()<=160&&!text.contains('\n')&&!text.contains('\r')&&color.isValid()&&opacity>=0&&opacity<=100&&scale>=1&&scale<=30&&position>=0&&position<=8;}
    QString key()const{return QStringLiteral("%1:%2:%3:%4:%5:").arg(color.name(QColor::HexArgb)).arg(opacity).arg(scale).arg(position).arg(text.size())+text+":"+QString::number(logo.cacheKey());}
    bool empty()const{return text.isEmpty()&&logo.isNull();}
};
inline bool applyWatermark(QImage& image,const Watermark& mark){
    if(image.isNull()||!mark.valid())return false;
    if(mark.empty()||mark.opacity==0||(mark.logo.isNull()&&mark.color.alpha()==0))return true;
    if(image.format()!=QImage::Format_ARGB32_Premultiplied)image=image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if(image.isNull())return false;
    const int edge=qMin(image.width(),image.height());
    const qreal margin=qMax(qreal(1),edge*.025);
    const QRectF area=QRectF(image.rect()).adjusted(margin,margin,-margin,-margin);
    if(area.width()<1||area.height()<1)return true;
    QPainter painter(&image);painter.setRenderHint(QPainter::TextAntialiasing);
    if(!mark.logo.isNull()){
        const qreal side=qMax(qreal(1),edge*mark.scale/100.);
        QSizeF size(mark.logo.size());size.scale(QSizeF(side,side),Qt::KeepAspectRatio);
        size.scale(QSizeF(qMin(size.width(),area.width()),qMin(size.height(),area.height())),Qt::KeepAspectRatio);
        const int column=mark.position%3,row=mark.position/3;
        const QPointF origin(area.left()+(area.width()-size.width())*column/2.,area.top()+(area.height()-size.height())*row/2.);
        painter.setOpacity(mark.opacity/100.);painter.setRenderHint(QPainter::SmoothPixmapTransform);painter.drawImage(QRectF(origin,size),mark.logo);
        return true;
    }
    QFont font=painter.font();font.setBold(true);font.setPixelSize(qMax(1,qRound(edge*mark.scale/100.)));
    QFontMetricsF metrics(font);
    const qreal fit=qMin(area.width()/qMax(qreal(1),metrics.horizontalAdvance(mark.text)),area.height()/qMax(qreal(1),metrics.height()));
    if(fit<1)font.setPixelSize(qMax(1,int(font.pixelSize()*fit)));
    painter.setFont(font);painter.setClipRect(area);
    QColor color=mark.color;color.setAlpha(qRound(color.alpha()*mark.opacity/100.));painter.setPen(color);
    const int horizontal=mark.position%3,vertical=mark.position/3;
    const int flags=(horizontal==0?Qt::AlignLeft:horizontal==1?Qt::AlignHCenter:Qt::AlignRight)|
        (vertical==0?Qt::AlignTop:vertical==1?Qt::AlignVCenter:Qt::AlignBottom)|Qt::TextSingleLine;
    painter.drawText(area,flags,mark.text);return true;
}
struct PhotoSettings {
    Adjustments adjust;
    Watermark watermark;
    int left=0,top=0,right=0,bottom=0,quarterTurns=0;
    bool valid()const{
        return adjust.valid()&&watermark.valid()&&left>=0&&top>=0&&right>=0&&bottom>=0&&
            left<=99&&right<=99&&top<=99&&bottom<=99&&left+right<100&&top+bottom<100&&quarterTurns>=0&&quarterTurns<4;
    }
    QString key()const{return adjust.key()+QStringLiteral(":%1:%2:%3:%4:%5").arg(left).arg(top).arg(right).arg(bottom).arg(quarterTurns)+":"+watermark.key();}
};
inline QImage processPhoto(const QImage& source,const PhotoSettings& s,bool drawMark=true){
    if(source.isNull()||!s.valid()||qint64(source.width())*source.height()>40000000)return {};
    const QRectF crop(source.width()*s.left/100.,source.height()*s.top/100.,
        source.width()*(100-s.left-s.right)/100.,source.height()*(100-s.top-s.bottom)/100.);
    const QRect rect=crop.toAlignedRect().intersected(source.rect());
    if(rect.isEmpty())return {};
    auto result=adjustImage(rect==source.rect()?source:source.copy(rect),s.adjust);
    if(s.quarterTurns){QTransform transform;transform.rotate(s.quarterTurns*90);result=result.transformed(transform);}
    if(drawMark&&!applyWatermark(result,s.watermark))return {};
    return result;
}
inline QImage readPhoto(const QString& path){
    QFileInfo file(path);if(!file.isFile()||file.size()>128LL*1024*1024)return {};
    QImageReader reader(path);reader.setAutoTransform(true);
    const auto s=reader.size();if(s.isEmpty()||qint64(s.width())*s.height()>40000000)return {};
    auto image=reader.read();
    if(image.isNull()||qint64(image.width())*image.height()>40000000)return {};
    return image;
}
inline bool exportPhoto(const QImage& source,const PhotoSettings& settings,const QSize& size,
                        const QString& path,const QByteArray& format,int quality){
    if(size.isEmpty()||size.width()>8192||size.height()>8192||qint64(size.width())*size.height()>40000000||
       (format!="png"&&format!="jpeg"&&format!="webp")||quality<0||quality>100)return false;
    if(!QImageWriter::supportedImageFormats().contains(format))return false;
    auto result=processPhoto(source,settings,false);
    if(result.isNull())return false;
    if(result.size()!=size)result=result.scaled(size,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    if(result.isNull()||!applyWatermark(result,settings.watermark))return false;
    if(format=="jpeg"&&result.hasAlphaChannel()){
        QImage flattened(result.size(),QImage::Format_RGB32);if(flattened.isNull())return false;
        flattened.fill(Qt::white);QPainter painter(&flattened);painter.drawImage(0,0,result);painter.end();result=std::move(flattened);
    }
    QSaveFile file(path);file.setDirectWriteFallback(false);if(!file.open(QIODevice::WriteOnly))return false;
    QImageWriter writer(&file,format);
    if(format!="png")writer.setQuality(quality);
    return writer.write(result)&&file.commit();
}
struct BatchOptions {
    QSize limit{1920,1080};QByteArray format="jpeg";int quality=85;
    bool resize=true,allowUpscale=false;PhotoSettings settings;
};
struct BatchResult {QString source,output,error;QSize size;};
inline BatchResult convertBatchPhoto(const QString& source,const QDir& output,const BatchOptions& opt){
    BatchResult result;result.source=source;
    if(!output.exists()||!opt.settings.valid()||opt.quality<0||opt.quality>100||
        (opt.format!="png"&&opt.format!="jpeg"&&opt.format!="webp")||
        (opt.resize&&(opt.limit.isEmpty()||opt.limit.width()>8192||opt.limit.height()>8192))){
        result.error=QStringLiteral("Cấu hình xuất ảnh không hợp lệ.");return result;
    }
    const auto image=readPhoto(source);
    if(image.isNull()){result.error=QStringLiteral("Không đọc được ảnh.");return result;}
    const auto& s=opt.settings;
    const QRectF crop(image.width()*s.left/100.,image.height()*s.top/100.,
        image.width()*(100-s.left-s.right)/100.,image.height()*(100-s.top-s.bottom)/100.);
    QSize size=crop.toAlignedRect().intersected(image.rect()).size();
    if(s.quarterTurns%2)size.transpose();
    if(opt.resize&&(opt.allowUpscale||size.width()>opt.limit.width()||size.height()>opt.limit.height()))size.scale(opt.limit,Qt::KeepAspectRatio);
    const auto base=QFileInfo(source).completeBaseName()+QStringLiteral("-edited");
    const auto suffix=opt.format=="jpeg"?QStringLiteral(".jpg"):QStringLiteral(".")+QString::fromLatin1(opt.format);
    // Render completely in a private sibling directory first. A zero-byte
    // reservation in the final directory may be visible to other applications
    // and can be replaced externally before QSaveFile commits over it.
    QTemporaryDir staging(output.filePath(QStringLiteral(".dung-image-XXXXXX")));
    if(!staging.isValid()){result.error=QStringLiteral("Không tạo được thư mục xuất tạm.");return result;}
    const auto staged=staging.filePath(QStringLiteral("image")+suffix);
    if(!exportPhoto(image,s,size,staged,opt.format,opt.quality)){
        result.error=QStringLiteral("Không xuất được ảnh hoặc vượt giới hạn kích thước.");return result;
    }
    // Publish the completed image without replacing an existing path.
    // No copy fallback: on a filesystem without hard links, fail safely.
    auto nativePath=[](const QString& p){
#ifdef Q_OS_WIN
        return std::filesystem::path(p.toStdWString());
#else
        return std::filesystem::path(QFile::encodeName(p).constData());
#endif
    };
    for(int i=0;i<10000;++i){
        const auto path=output.filePath(base+(i?QStringLiteral("-%1").arg(i):QString())+suffix);
        std::error_code ec;
        std::filesystem::create_hard_link(nativePath(staged),nativePath(path),ec);
        if(!ec){result.output=path;result.size=size;return result;}
        if(ec==std::errc::file_exists||QFileInfo::exists(path)||QFileInfo(path).isSymLink())continue;
        result.error=QStringLiteral("Không xuất an toàn vào thư mục đích. Hãy chọn ổ đĩa hỗ trợ liên kết cứng (NTFS hoặc hệ tệp Linux tương thích).");
        return result;
    }
    result.error=QStringLiteral("Quá nhiều tệp trùng tên.");return result;
}
// Crop coordinates always refer to the unrotated, EXIF-corrected source.
class CropCanvas final:public QWidget {
public:
    CropCanvas(QImage image,const PhotoSettings& settings,QWidget* parent=nullptr)
        :QWidget(parent),image_(std::move(image)),crop_(settings.left,settings.top,100-settings.left-settings.right,100-settings.top-settings.bottom){
        setMinimumSize(280,200);setCursor(Qt::CrossCursor);setFocusPolicy(Qt::StrongFocus);
    }
    QRect selection()const{return crop_;}
    QRectF imageRect()const{
        if(image_.isNull())return {};
        QSizeF sz=image_.size();sz.scale(QSizeF(qMax(1,width()-20),qMax(1,height()-20)),Qt::KeepAspectRatio);
        return QRectF(QPointF((width()-sz.width())/2,(height()-sz.height())/2),sz);
    }
    void reset(){crop_=QRect(0,0,100,100);update();if(changed)changed();}
    std::function<void()> changed;
protected:
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.fillRect(rect(),QColor("#1F2937"));p.setRenderHint(QPainter::SmoothPixmapTransform);
        const auto area=imageRect();if(area.isEmpty())return;
        p.drawImage(area,image_);
        const QRectF cut(area.left()+area.width()*crop_.x()/100.,area.top()+area.height()*crop_.y()/100.,
            area.width()*crop_.width()/100.,area.height()*crop_.height()/100.);
        QPainterPath mask;mask.addRect(area);mask.addRect(cut);mask.setFillRule(Qt::OddEvenFill);
        p.fillPath(mask,QColor(0,0,0,150));
        QPen line(Qt::white,1);line.setCosmetic(true);p.setPen(line);p.setBrush(Qt::NoBrush);p.drawRect(cut);
        line.setColor(QColor(255,255,255,150));line.setStyle(Qt::DashLine);p.setPen(line);
        for(int i=1;i<=2;++i){
            const qreal x=cut.left()+cut.width()*i/3,y=cut.top()+cut.height()*i/3;
            p.drawLine(QPointF(x,cut.top()),QPointF(x,cut.bottom()));p.drawLine(QPointF(cut.left(),y),QPointF(cut.right(),y));
        }
    }
    void mousePressEvent(QMouseEvent* e)override{
        if(e->button()!=Qt::LeftButton||!imageRect().contains(e->position()))return;
        anchor_=percent(e->position());dragging_=true;e->accept();
    }
    void mouseMoveEvent(QMouseEvent* e)override{if(dragging_){select(percent(e->position()));e->accept();}}
    void mouseReleaseEvent(QMouseEvent* e)override{
        if(dragging_&&e->button()==Qt::LeftButton){dragging_=false;select(percent(e->position()));e->accept();}
    }
private:
    QPoint percent(const QPointF& point)const{
        const auto area=imageRect();if(area.isEmpty())return {};
        return {qBound(0,qRound((point.x()-area.left())*100/area.width()),100),
                qBound(0,qRound((point.y()-area.top())*100/area.height()),100)};
    }
    void select(const QPoint& end){
        const int x=qMin(anchor_.x(),end.x()),y=qMin(anchor_.y(),end.y());
        const int w=qAbs(anchor_.x()-end.x()),h=qAbs(anchor_.y()-end.y());
        if(!w||!h)return;
        crop_=QRect(x,y,w,h);update();if(changed)changed();
    }
    QImage image_;QRect crop_;QPoint anchor_;bool dragging_=false;
};
class ImagePage final:public QWidget {
public:
    explicit ImagePage(QWidget* parent=nullptr):QWidget(parent){
        setObjectName("DungImagePage");
        auto* root=new QVBoxLayout(this);root->setContentsMargins(14,12,14,12);root->setSpacing(8);
        auto* header=new QHBoxLayout;auto* title=new QLabel(tr("Basic Image"),this);title->setStyleSheet("font-size:21px;font-weight:700;");
        header->addWidget(title);header->addStretch();status=new QLabel(this);status->setTextFormat(Qt::PlainText);header->addWidget(status);root->addLayout(header);
        auto button=[this](QBoxLayout* layout,const QString& label,std::function<void()> action){
            auto* b=new QPushButton(label,this);b->setMinimumHeight(32);layout->addWidget(b);
            connect(b,&QPushButton::clicked,this,[action=std::move(action)]{action();});return b;
        };
        auto* bar=new QHBoxLayout;
        auto* editBar=new QHBoxLayout;
        button(bar,tr("Mở ảnh"),[this]{const auto path=QFileDialog::getOpenFileName(this,tr("Mở ảnh"),{},tr("Ảnh (*.png *.jpg *.jpeg *.webp *.bmp *.gif)"));if(!path.isEmpty())openFile(path);});
        auto* pasteImage=button(bar,tr("Dán ảnh"),[this]{if(!pasteClipboardImage()&&QApplication::clipboard()->image().isNull())QMessageBox::information(this,tr("Dán ảnh"),tr("Clipboard chưa có ảnh hợp lệ."));});pasteImage->setObjectName("ImagePasteClipboard");
        button(bar,tr("Xử lý hàng loạt"),[this]{batchDialog();});
        undoBtn=button(editBar,tr("Hoàn tác"),[this]{undo();});redoBtn=button(editBar,tr("Làm lại"),[this]{redo();});
        resetBtn=button(editBar,tr("Khôi phục"),[this]{apply(PhotoSettings{});});
        cropBtn=button(editBar,tr("Cắt bằng chuột"),[this]{cropDialog();});
        watermarkBtn=button(editBar,tr("Watermark"),[this]{watermarkDialog();});
        original=new QCheckBox(tr("Xem ảnh gốc"),this);editBar->addWidget(original);editBar->addStretch();
        bar->addStretch();
        exportBtn=button(bar,tr("Xuất ảnh"),[this]{exportDialog();});
        sendOffice=button(bar,tr("Sang Office"),[this]{if(officeImageTarget)officeImageTarget(renderForOffice());});sendOffice->setObjectName("ImageSendOffice");sendOffice->setToolTip(tr("Chèn ảnh đã chỉnh sửa vào tài liệu Office đang mở"));root->addLayout(bar);root->addLayout(editBar);
        auto* body=new QHBoxLayout;root->addLayout(body,1);
        preview=new QLabel(tr("Mở ảnh để bắt đầu chỉnh sửa"),this);preview->setObjectName("ImagePreview");
        preview->setAlignment(Qt::AlignCenter);preview->setMinimumSize(180,160);preview->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        preview->setStyleSheet("background:#E4E9F0;border:1px solid #CED7E4;border-radius:8px;");body->addWidget(preview,1);
        auto* controls=new QWidget(this);auto* form=new QFormLayout(controls);form->setContentsMargins(10,10,10,10);
        auto spin=[&](const QString& label,int lo,int hi,int value){
            auto* s=new QSpinBox(controls);s->setRange(lo,hi);s->setValue(value);s->setSuffix("%");form->addRow(label,s);return s;
        };
        brightness=spin(tr("Độ sáng"),-100,100,0);contrast=spin(tr("Tương phản"),-100,100,0);
        saturation=spin(tr("Bão hòa"),-100,100,0);opacity=spin(tr("Độ đậm"),0,100,100);
        left=spin(tr("Cắt trái"),0,99,0);top=spin(tr("Cắt trên"),0,99,0);right=spin(tr("Cắt phải"),0,99,0);bottom=spin(tr("Cắt dưới"),0,99,0);
        gray=new QCheckBox(tr("Đen trắng"),controls);flipH=new QCheckBox(tr("Lật ngang"),controls);flipV=new QCheckBox(tr("Lật dọc"),controls);
        form->addRow(gray);form->addRow(flipH);form->addRow(flipV);
        rotation=new QComboBox(controls);rotation->addItems({"0°","90°","180°","270°"});form->addRow(tr("Xoay ảnh"),rotation);
        applyBtn=new QPushButton(tr("Áp dụng chỉnh sửa"),controls);form->addRow(applyBtn);
        auto* note=new QLabel(tr("Ảnh gốc không bị thay đổi. Xuất sang một tệp mới khi hoàn tất."),controls);note->setWordWrap(true);form->addRow(note);
        panel=new QScrollArea(this);panel->setWidgetResizable(true);panel->setWidget(controls);panel->setFixedWidth(268);body->addWidget(panel);
        timer=new QTimer(this);timer->setSingleShot(true);timer->setInterval(60);
        connect(timer,&QTimer::timeout,this,[this]{refreshPreview();});
        auto schedule=[this]{if(!syncing)timer->start();};
        for(auto* s:{brightness,contrast,saturation,opacity,left,top,right,bottom})connect(s,qOverload<int>(&QSpinBox::valueChanged),this,schedule);
        for(auto* b:{gray,flipH,flipV,original})connect(b,&QCheckBox::toggled,this,schedule);
        connect(rotation,&QComboBox::currentIndexChanged,this,schedule);
        connect(applyBtn,&QPushButton::clicked,this,[this]{apply(draft());});
        refresh();
    }
    bool openFile(const QString& path){
        const auto loaded=readPhoto(path);
        if(loaded.isNull()){QMessageBox::warning(this,tr("Mở ảnh"),tr("Ảnh không hợp lệ hoặc vượt giới hạn 40 triệu pixel."));return false;}
        return openImage(loaded,path);
    }
    bool pasteClipboardImage(){
        const auto* mime=QApplication::clipboard()->mimeData();if(!mime||!mime->hasImage())return false;
        return openImage(QApplication::clipboard()->image(),QString());
    }
    bool openImage(const QImage& loaded,const QString& path={}){
        if(loaded.isNull()||qint64(loaded.width())*loaded.height()>40000000)return false;
        if(!confirmDiscard())return false;
        source=loaded;sourcePath=path;small=source.scaled(QSize(1000,1000),Qt::KeepAspectRatio,Qt::SmoothTransformation);
        current={};past.clear();future.clear();exported=path.isEmpty()?QString():current.key();sync();refresh();return true;
    }
    bool confirmDiscard(){
        if(source.isNull()||(draft().key()==exported&&current.key()==exported))return true;
        const auto result=QMessageBox::warning(this,tr("Ảnh chưa xuất"),tr("Bạn có muốn bỏ thay đổi chưa xuất thành tệp ảnh mới?"),QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel);
        return result==QMessageBox::Discard;
    }
    bool apply(PhotoSettings s){
        if(source.isNull()||!s.valid())return false;
        if(s.key()!=current.key()){past.append(current);if(past.size()>64)past.removeFirst();future.clear();current=s;}
        sync();refresh();return true;
    }
    bool undo(){if(past.isEmpty())return false;future.append(current);current=past.takeLast();sync();refresh();return true;}
    bool redo(){if(future.isEmpty())return false;past.append(current);current=future.takeLast();sync();refresh();return true;}
    PhotoSettings settings()const{return current;}
    QImage renderForOffice()const{
        if(source.isNull())return {};
        const auto s=draft();if(!s.valid())return {};
        const QImage bounded=source.width()>3840||source.height()>3840?source.scaled(QSize(3840,3840),Qt::KeepAspectRatio,Qt::SmoothTransformation):source;
        return processPhoto(bounded,s);
    }
    void setOfficeImageTarget(std::function<void(const QImage&)> target){officeImageTarget=std::move(target);refresh();}
    bool exportTo(const QString& path,const QSize& size,const QByteArray& format,int quality=90){
        if(source.isNull()||path.isEmpty())return false;
        if(!sourcePath.isEmpty()){
        const QFileInfo input(sourcePath),output(path);
        const auto inputPath=input.canonicalFilePath(),outputPath=output.canonicalFilePath();
        // Explicitly protect original file, including symlink aliases.
        if(!inputPath.isEmpty()&&(!outputPath.isEmpty()&&inputPath==outputPath))return false;
#ifdef Q_OS_WIN
        if(input.absoluteFilePath().compare(output.absoluteFilePath(),Qt::CaseInsensitive)==0)return false;
#else
        if(input.absoluteFilePath()==output.absoluteFilePath())return false;
#endif
        }
        const auto s=draft();if(!s.valid()||!exportPhoto(source,s,size,path,format,quality))return false;
        apply(s);exported=current.key();refresh();return true;
    }
protected:
    void resizeEvent(QResizeEvent* event)override{QWidget::resizeEvent(event);if(timer)timer->start();}
private:
    PhotoSettings draft()const{
        PhotoSettings s;s.watermark=current.watermark;
        s.adjust={brightness->value(),contrast->value(),saturation->value(),opacity->value(),gray->isChecked(),flipH->isChecked(),flipV->isChecked()};
        s.left=left->value();s.top=top->value();s.right=right->value();s.bottom=bottom->value();s.quarterTurns=rotation->currentIndex();return s;
    }
    void sync(){
        syncing=true;brightness->setValue(current.adjust.brightness);contrast->setValue(current.adjust.contrast);
        saturation->setValue(current.adjust.saturation);opacity->setValue(current.adjust.opacity);
        left->setValue(current.left);top->setValue(current.top);right->setValue(current.right);bottom->setValue(current.bottom);
        gray->setChecked(current.adjust.gray);flipH->setChecked(current.adjust.flipH);flipV->setChecked(current.adjust.flipV);rotation->setCurrentIndex(current.quarterTurns);syncing=false;
    }
    void refresh(){
        const bool ready=!source.isNull();panel->setEnabled(ready);exportBtn->setEnabled(ready);sendOffice->setEnabled(ready&&bool(officeImageTarget)&&draft().valid());
        undoBtn->setEnabled(!past.isEmpty());redoBtn->setEnabled(!future.isEmpty());resetBtn->setEnabled(ready);original->setEnabled(ready);cropBtn->setEnabled(ready);watermarkBtn->setEnabled(ready);
        refreshPreview();
    }
    void refreshPreview(){
        if(source.isNull()){status->setText(tr("Chưa có ảnh"));return;}
        const auto s=draft();applyBtn->setEnabled(s.valid());exportBtn->setEnabled(s.valid());sendOffice->setEnabled(s.valid()&&bool(officeImageTarget));
        status->setText(tr("%1 × %2 px · %3").arg(source.width()).arg(source.height()).arg(s.key()==exported?tr("Ảnh nguồn được giữ nguyên"):tr("Chưa xuất")));
        if(!s.valid()){preview->setText(tr("Vùng cắt không hợp lệ"));return;}
        const auto image=original->isChecked()?small:processPhoto(small,s);
        preview->setPixmap(QPixmap::fromImage(image.scaled(preview->size()-QSize(16,16),Qt::KeepAspectRatio,Qt::SmoothTransformation)));
    }
    bool editWatermark(Watermark& mark,const QImage& sample){
        QDialog dialog(this);dialog.setWindowTitle(tr("Watermark chữ hoặc logo"));dialog.resize(540,500);
        auto* root=new QVBoxLayout(&dialog);
        auto* preview=new QLabel(&dialog);preview->setAlignment(Qt::AlignCenter);preview->setMinimumHeight(160);root->addWidget(preview);
        auto* form=new QFormLayout;root->addLayout(form);
        Watermark candidate=mark;
        auto* text=new QLineEdit(mark.text,&dialog);text->setMaxLength(160);form->addRow(tr("Nội dung"),text);
        auto* logoRow=new QWidget(&dialog);auto* logoLayout=new QHBoxLayout(logoRow);logoLayout->setContentsMargins(0,0,0,0);
        auto* chooseLogo=new QPushButton(tr("Chọn logo PNG"),logoRow);auto* clearLogo=new QPushButton(tr("Bỏ logo"),logoRow);
        logoLayout->addWidget(chooseLogo);logoLayout->addWidget(clearLogo);form->addRow(tr("Logo"),logoRow);
        auto* position=new QComboBox(&dialog);position->addItems({tr("Trên trái"),tr("Trên giữa"),tr("Trên phải"),tr("Giữa trái"),tr("Chính giữa"),tr("Giữa phải"),tr("Dưới trái"),tr("Dưới giữa"),tr("Dưới phải")});position->setCurrentIndex(mark.position);form->addRow(tr("Vị trí"),position);
        auto* opacity=new QSpinBox(&dialog);opacity->setRange(0,100);opacity->setValue(mark.opacity);opacity->setSuffix("%");form->addRow(tr("Độ đậm"),opacity);
        auto* scale=new QSpinBox(&dialog);scale->setRange(1,30);scale->setValue(mark.scale);scale->setSuffix("%");form->addRow(tr("Cỡ theo cạnh ngắn"),scale);
        auto* color=new QPushButton(candidate.color.name(QColor::HexArgb),&dialog);form->addRow(tr("Màu chữ"),color);
        const QImage base=sample.scaled(QSize(460,200),Qt::KeepAspectRatio,Qt::SmoothTransformation);
        auto update=[&]{candidate.text=text->text();candidate.position=position->currentIndex();candidate.opacity=opacity->value();candidate.scale=scale->value();
            const bool hasLogo=!candidate.logo.isNull();text->setEnabled(!hasLogo);color->setEnabled(!hasLogo);clearLogo->setEnabled(hasLogo);
            chooseLogo->setText(hasLogo?tr("Đổi logo PNG"):tr("Chọn logo PNG"));
            auto img=base.copy();if(applyWatermark(img,candidate))preview->setPixmap(QPixmap::fromImage(img));
        };
        connect(chooseLogo,&QPushButton::clicked,&dialog,[&]{
            const auto path=QFileDialog::getOpenFileName(&dialog,tr("Chọn logo"),{},tr("PNG (*.png)"));if(path.isEmpty())return;
            const QFileInfo info(path);QImageReader reader(path,"png");const auto size=reader.size();
            if(info.size()>16LL*1024*1024||size.isEmpty()||qint64(size.width())*size.height()>16000000){
                QMessageBox::warning(&dialog,tr("Logo"),tr("Logo không hợp lệ hoặc quá lớn."));return;
            }
            if(size.width()>1024||size.height()>1024)reader.setScaledSize(size.scaled(QSize(1024,1024),Qt::KeepAspectRatio));
            auto image=reader.read();if(image.isNull()||image.width()>1024||image.height()>1024){QMessageBox::warning(&dialog,tr("Logo"),tr("Không đọc được logo PNG."));return;}
            candidate.logo=image.convertToFormat(QImage::Format_ARGB32_Premultiplied);update();
        });
        connect(clearLogo,&QPushButton::clicked,&dialog,[&]{candidate.logo=QImage();update();});
        connect(text,&QLineEdit::textChanged,&dialog,[&]{update();});
        connect(position,&QComboBox::currentIndexChanged,&dialog,[&]{update();});
        for(auto* s:{opacity,scale})connect(s,qOverload<int>(&QSpinBox::valueChanged),&dialog,[&]{update();});
        connect(color,&QPushButton::clicked,&dialog,[&]{auto c=QColorDialog::getColor(candidate.color,&dialog,tr("Màu watermark"),QColorDialog::ShowAlphaChannel);if(c.isValid()){candidate.color=c;color->setText(c.name(QColor::HexArgb));update();}});
        auto* note=new QLabel(tr("Logo thay thế chữ, giữ alpha PNG. Bỏ logo và để trống chữ để tắt watermark. Dấu được vẽ sau crop, xoay và resize."),&dialog);note->setWordWrap(true);root->addWidget(note);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);root->addWidget(buttons);
        connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        update();if(dialog.exec()!=QDialog::Accepted||!candidate.valid())return false;
        mark=candidate;return true;
    }
    void watermarkDialog(){
        if(source.isNull())return;
        auto s=draft();if(!s.valid())return;
        const auto sample=processPhoto(small,s,false);
        if(editWatermark(s.watermark,sample)&&apply(s)){original->setChecked(false);refreshPreview();}
    }
    void cropDialog(){
        if(source.isNull())return;
        auto s=draft();if(!s.valid()){s.left=s.top=s.right=s.bottom=0;}
        QDialog dialog(this);dialog.setWindowTitle(tr("Cắt ảnh trực quan"));dialog.resize(820,600);
        auto* root=new QVBoxLayout(&dialog);
        auto* info=new QLabel(tr("Kéo chuột để chọn vùng giữ lại trên ảnh gốc. Xoay/lật và màu sắc được áp dụng sau khi cắt."),&dialog);info->setWordWrap(true);root->addWidget(info);
        auto* canvas=new CropCanvas(small,s,&dialog);canvas->setObjectName("ImageCropCanvas");root->addWidget(canvas,1);
        auto* row=new QHBoxLayout;auto* dimensions=new QLabel(&dialog);row->addWidget(dimensions,1);
        auto* reset=new QPushButton(tr("Chọn toàn ảnh"),&dialog);row->addWidget(reset);root->addLayout(row);
        auto update=[&]{const auto r=canvas->selection();dimensions->setText(tr("Vùng giữ lại: %1% × %2% · khoảng %3 × %4 px").arg(r.width()).arg(r.height()).arg(qRound(source.width()*r.width()/100.)).arg(qRound(source.height()*r.height()/100.)));};
        canvas->changed=update;connect(reset,&QPushButton::clicked,canvas,[canvas]{canvas->reset();});update();
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);root->addWidget(buttons);
        connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        if(dialog.exec()!=QDialog::Accepted)return;
        const auto r=canvas->selection();s.left=r.x();s.top=r.y();s.right=100-r.x()-r.width();s.bottom=100-r.y()-r.height();
        if(apply(s)){original->setChecked(false);refreshPreview();}
    }
    void batchDialog(){
        const auto paths=QFileDialog::getOpenFileNames(this,tr("Chọn ảnh xử lý hàng loạt"),{},tr("Ảnh (*.png *.jpg *.jpeg *.webp *.bmp *.gif)"));
        if(paths.isEmpty())return;
        if(paths.size()>500){QMessageBox::warning(this,tr("Xử lý hàng loạt"),tr("Tối đa 500 ảnh mỗi lượt."));return;}
        QDialog dialog(this);dialog.setWindowTitle(tr("Xử lý %1 ảnh").arg(paths.size()));auto* form=new QFormLayout(&dialog);
        auto* format=new QComboBox(&dialog);
        for(const auto& f:QList<QByteArray>{"jpeg","png","webp"})if(QImageWriter::supportedImageFormats().contains(f))format->addItem(QString::fromLatin1(f).toUpper(),f);
        form->addRow(tr("Định dạng đích"),format);
        auto* resize=new QCheckBox(tr("Giới hạn kích thước, giữ tỷ lệ"),&dialog);resize->setChecked(true);form->addRow(resize);
        auto* width=new QSpinBox(&dialog);auto* height=new QSpinBox(&dialog);
        width->setRange(1,8192);height->setRange(1,8192);width->setValue(1920);height->setValue(1080);
        form->addRow(tr("Rộng tối đa"),width);form->addRow(tr("Cao tối đa"),height);
        auto* upscale=new QCheckBox(tr("Cho phép phóng ảnh nhỏ"),&dialog);form->addRow(upscale);
        auto* quality=new QSpinBox(&dialog);quality->setRange(1,100);quality->setValue(85);form->addRow(tr("Chất lượng JPG/WebP"),quality);
        auto* useCurrent=new QCheckBox(tr("Áp dụng chỉnh màu/crop/xoay hiện tại"),&dialog);
        useCurrent->setEnabled(!source.isNull()&&draft().valid());form->addRow(useCurrent);
        Watermark batchMark;
        auto* markButton=new QPushButton(tr("Watermark hàng loạt…"),&dialog);form->addRow(markButton);
        connect(markButton,&QPushButton::clicked,&dialog,[&]{QImage sample(640,360,QImage::Format_RGB32);sample.fill(QColor("#64748B"));if(editWatermark(batchMark,sample))markButton->setText(batchMark.empty()?tr("Watermark hàng loạt…"):tr("Watermark đã chọn"));});
        auto* note=new QLabel(tr("Không ghi đè ảnh cũ. Ảnh động chỉ lấy khung hình đầu; JPG có nền trắng."),&dialog);note->setWordWrap(true);form->addRow(note);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);form->addRow(buttons);
        connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        if(dialog.exec()!=QDialog::Accepted)return;
        const auto target=QFileDialog::getExistingDirectory(this,tr("Chọn thư mục xuất ảnh"));if(target.isEmpty())return;
        BatchOptions options;options.format=format->currentData().toByteArray();options.limit={width->value(),height->value()};
        options.resize=resize->isChecked();options.allowUpscale=upscale->isChecked();options.quality=quality->value();
        if(useCurrent->isChecked())options.settings=draft();
        if(!batchMark.empty())options.settings.watermark=batchMark;
        // Work in a single worker, one full-size image at a time. Cancel between files.
        // Keep the modal window visible after a stop request until the worker finishes.
        // This prevents another batch or closing the editor while a file is being written.
        struct BatchProgress final:QDialog {
            using QDialog::QDialog;
            std::function<void()> requestStop;
            void reject()override{if(requestStop)requestStop();}
        };
        BatchProgress progress(this);progress.setWindowTitle(tr("Xử lý hàng loạt"));
        progress.setWindowModality(Qt::ApplicationModal);progress.setMinimumWidth(360);
        auto* progressLayout=new QVBoxLayout(&progress);
        auto* progressText=new QLabel(tr("Đang xử lý ảnh…"),&progress);progressLayout->addWidget(progressText);
        auto* progressBar=new QProgressBar(&progress);progressBar->setRange(0,int(paths.size()));progressBar->setValue(0);progressLayout->addWidget(progressBar);
        auto* stopButton=new QPushButton(tr("Dừng sau ảnh hiện tại"),&progress);progressLayout->addWidget(stopButton);
        auto cancelled=std::make_shared<std::atomic_bool>(false);
        auto results=std::make_shared<QVector<BatchResult>>();
        progress.requestStop=[&]{cancelled->store(true);stopButton->setEnabled(false);progressText->setText(tr("Đang hoàn tất ảnh hiện tại trước khi dừng…"));};
        connect(stopButton,&QPushButton::clicked,&progress,[&]{progress.requestStop();});
        auto* worker=QThread::create([paths,target,options,cancelled,results,progressBar]{
            for(const auto& path:paths){
                if(cancelled->load())break;
                results->append(convertBatchPhoto(path,QDir(target),options));
                const int count=int(results->size());
                // The progress dialog outlives the worker; widget updates are queued.
                QMetaObject::invokeMethod(progressBar,[progressBar,count]{progressBar->setValue(count);},Qt::QueuedConnection);
            }
        });
        connect(worker,&QThread::finished,&progress,&QDialog::accept,Qt::QueuedConnection);
        QTimer::singleShot(0,&progress,[worker]{worker->start();});
        progress.exec();cancelled->store(true);worker->wait();delete worker;
        int ok=0;QStringList errors;
        for(const auto& result:*results)if(result.error.isEmpty())++ok;else if(errors.size()<12)errors.append(QFileInfo(result.source).fileName()+": "+result.error);
        QMessageBox::information(this,tr("Kết quả xử lý ảnh"),tr("Thành công %1/%2 ảnh. Lỗi %3. Chưa xử lý %4.\n%5")
            .arg(ok).arg(paths.size()).arg(results->size()-ok).arg(paths.size()-results->size()).arg(errors.join('\n')));
    }
    void exportDialog(){
        const auto s=draft();if(source.isNull()||!s.valid())return;
        const QRectF crop(source.width()*s.left/100.,source.height()*s.top/100.,source.width()*(100-s.left-s.right)/100.,source.height()*(100-s.top-s.bottom)/100.);
        QSize size=crop.toAlignedRect().intersected(source.rect()).size();if(s.quarterTurns%2)size.transpose();
        QDialog dialog(this);dialog.setWindowTitle(tr("Xuất ảnh"));auto* form=new QFormLayout(&dialog);
        auto* format=new QComboBox(&dialog);for(const auto& f:QList<QByteArray>{"png","jpeg","webp"})if(QImageWriter::supportedImageFormats().contains(f))format->addItem(QString::fromLatin1(f).toUpper(),f);
        form->addRow(tr("Định dạng"),format);
        auto* width=new QSpinBox(&dialog);auto* height=new QSpinBox(&dialog);width->setRange(1,8192);height->setRange(1,8192);const QSize initial=size.scaled(size.boundedTo(QSize(8192,8192)),Qt::KeepAspectRatio);
        width->setValue(qMax(1,initial.width()));height->setValue(qMax(1,initial.height()));
        form->addRow(tr("Chiều rộng px"),width);form->addRow(tr("Chiều cao px"),height);
        auto* ratio=new QCheckBox(tr("Giữ tỷ lệ"),&dialog);ratio->setChecked(true);form->addRow(ratio);
        connect(width,qOverload<int>(&QSpinBox::valueChanged),&dialog,[&](int v){if(ratio->isChecked()){
            QSignalBlocker a(width),b(height);const int maxW=qMax(1,qMin(8192,int(8192.*size.width()/size.height())));
            width->setValue(qMin(v,maxW));height->setValue(qMax(1,qRound(width->value()*double(size.height())/size.width())));
        }});
        connect(height,qOverload<int>(&QSpinBox::valueChanged),&dialog,[&](int v){if(ratio->isChecked()){
            QSignalBlocker a(width),b(height);const int maxH=qMax(1,qMin(8192,int(8192.*size.height()/size.width())));
            height->setValue(qMin(v,maxH));width->setValue(qMax(1,qRound(height->value()*double(size.width())/size.height())));
        }});
        auto* quality=new QSpinBox(&dialog);quality->setRange(1,100);quality->setValue(90);form->addRow(tr("Chất lượng JPG/WebP"),quality);
        auto* info=new QLabel(tr("JPG không hỗ trợ trong suốt; vùng trong suốt sẽ thành màu trắng."),&dialog);info->setWordWrap(true);form->addRow(info);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);form->addRow(buttons);
        connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        if(dialog.exec()!=QDialog::Accepted)return;
        const auto f=format->currentData().toByteArray();const auto suffix=f=="jpeg"?QString("jpg"):QString::fromLatin1(f);
        auto path=QFileDialog::getSaveFileName(this,tr("Lưu ảnh mới"),sourcePath.isEmpty()?QStringLiteral("clipboard-edited.")+suffix:QFileInfo(sourcePath).absolutePath()+"/"+QFileInfo(sourcePath).completeBaseName()+"-edited."+suffix,
             tr("Ảnh (*.%1)").arg(suffix));
        if(path.isEmpty())return;if(!path.endsWith("."+suffix,Qt::CaseInsensitive))path+="."+suffix;
        if(!exportTo(path,QSize(width->value(),height->value()),f,quality->value()))QMessageBox::warning(this,tr("Xuất ảnh"),tr("Không xuất được ảnh. Chọn tệp khác ảnh gốc và kiểm tra kích thước."));
    }
    std::function<void(const QImage&)> officeImageTarget;
    QPushButton* sendOffice=nullptr;
    QImage source,small;QString sourcePath,exported;PhotoSettings current;QVector<PhotoSettings> past,future;
    bool syncing=false;QTimer* timer=nullptr;QLabel* preview=nullptr,*status=nullptr;
    QScrollArea* panel=nullptr;QPushButton* undoBtn=nullptr,*redoBtn=nullptr,*resetBtn=nullptr,*exportBtn=nullptr,*applyBtn=nullptr,*cropBtn=nullptr,*watermarkBtn=nullptr;
    QSpinBox* brightness=nullptr,*contrast=nullptr,*saturation=nullptr,*opacity=nullptr,*left=nullptr,*top=nullptr,*right=nullptr,*bottom=nullptr;
    QCheckBox* gray=nullptr,*flipH=nullptr,*flipV=nullptr,*original=nullptr;QComboBox* rotation=nullptr;
};
}
