// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "DesignDocument.h"
#include <QStringList>

namespace dung::design {
struct TemplateInfo { QString id,name,description; };
inline QVector<TemplateInfo> templates(bool diagram){
    if(diagram)return {
        {"flow",QString::fromUtf8("Quy trình 4 bước"),QString::fromUtf8("Bắt đầu, thực hiện, kiểm tra, hoàn thành")},
        {"mind",QString::fromUtf8("Sơ đồ tư duy"),QString::fromUtf8("Chủ đề trung tâm và bốn nhánh")},
        {"org",QString::fromUtf8("Sơ đồ tổ chức"),QString::fromUtf8("Quản lý và các bộ phận")},
        {"decision",QString::fromUtf8("Lưu đồ quyết định"),QString::fromUtf8("Điều kiện và hai hướng xử lý")}
    };
    return {
        {"banner",QString::fromUtf8("Banner hiện đại"),QString::fromUtf8("1280 × 720 · sự kiện, giới thiệu")},
        {"social",QString::fromUtf8("Bài đăng vuông"),QString::fromUtf8("1080 × 1080 · mạng xã hội")},
        {"poster",QString::fromUtf8("Poster sự kiện"),QString::fromUtf8("1080 × 1920 · khổ dọc")},
        {"certificate",QString::fromUtf8("Giấy chứng nhận"),QString::fromUtf8("1123 × 794 · khổ ngang")}
    };
}
inline Document makeTemplate(const QString& id){
    Document d;
    const QColor transparent(0,0,0,0);
    auto shape=[&](QString kind,QRectF bounds,QString text,QColor fill,QColor ink,int font=28,QColor stroke=QColor(0,0,0,0)){
        Node n;n.id=d.nextId++;n.kind=std::move(kind);n.bounds=bounds;n.text=std::move(text);n.fill=fill;n.ink=ink;n.stroke=stroke;n.font=font;
        d.nodes.append(n);return n.id;
    };
    auto text=[&](QRectF bounds,const QString& value,QColor color,int font){return shape("text",bounds,value,transparent,color,font);};
    auto box=[&](QRectF bounds,const QString& value,QColor fill,QColor ink,int font=28){return shape("rect",bounds,value,fill,ink,font);};
    auto connect=[&](int a,int b){d.links.append({a,b,QColor("#64748B")});};
    auto str=[](const char* v){return QString::fromUtf8(v);};
    const QColor navy("#172B4D"),white(Qt::white),blue("#315B98"),teal("#087F8C"),muted("#475569");
    if(id=="flow"||id=="mind"||id=="org"||id=="decision"){
        d.diagram=true;d.background=QColor("#F3F7FC");
        if(id=="flow"){
            text({120,30,1040,90},str("QUY TRÌNH LÀM VIỆC"),navy,42);
            int previous=0;
            const QStringList labels{str("01\nBắt đầu"),str("02\nThực hiện"),str("03\nKiểm tra"),str("04\nHoàn thành")};
            for(int i=0;i<4;++i){int n=box({55.+310*i,250,240,170},labels[i],i==3?teal:blue,white,32);if(previous)connect(previous,n);previous=n;}
        }else if(id=="mind"){
            text({120,20,1040,85},str("SƠ ĐỒ TƯ DUY"),navy,42);
            const int center=shape("ellipse",{480,275,320,170},str("Chủ đề chính"),navy,white,34);
            const QRectF rects[]={{60,150,290,130},{930,150,290,130},{60,510,290,130},{930,510,290,130}};
            for(int i=0;i<4;++i){int n=box(rects[i],str("Ý tưởng %1").arg(i+1),i%2?teal:blue,white,30);connect(center,n);}
        }else if(id=="org"){
            text({120,30,1040,90},str("CƠ CẤU TỔ CHỨC"),navy,42);
            int manager=box({470,155,340,130},str("Quản lý"),navy,white,34);
            for(int i=0;i<3;++i)connect(manager,box({100.+400*i,455,280,130},str("Bộ phận %1").arg(i+1),blue,white,30));
        }else{
            text({120,20,1040,90},str("LƯU ĐỒ QUYẾT ĐỊNH"),navy,40);
            int start=box({500,125,280,100},str("Bắt đầu"),teal,white);
            int decision=shape("diamond",{470,270,340,190},str("Đạt yêu cầu?"),QColor("#FDE9BD"),navy,30);
            connect(start,decision);
            connect(decision,box({160,535,340,110},str("Không · Xử lý lại"),QColor("#FADDDD"),navy));
            connect(decision,box({780,535,340,110},str("Có · Hoàn thành"),QColor("#D5F3E6"),navy));
        }
    }else if(id=="banner"){
        d.background=QColor("#132E43");
        shape("ellipse",{830,-90,530,530},{},QColor("#216D78"),white);
        shape("ellipse",{960,220,410,410},{},QColor("#DCA95D"),white);
        box({70,80,240,60},str("SỰ KIỆN MỚI"),teal,white,24);
        text({60,190,740,210},str("CÙNG TẠO NÊN\nĐIỀU KHÁC BIỆT"),white,65);
        text({80,420,700,100},str("Thêm thông tin sự kiện và thông điệp của bạn"),QColor("#D3E8E7"),30);
        box({80,570,340,75},str("KHÁM PHÁ NGAY"),QColor("#F5C678"),navy,28);
    }else if(id=="social"){
        d.page={1080,1080};d.background=QColor("#F8EBDD");
        shape("ellipse",{680,-120,520,520},{},QColor("#DCA95D"),white);
        box({75,80,250,65},str("BÀI VIẾT MỚI"),navy,white,25);
        text({80,220,920,320},str("Ý TƯỞNG\nMỖI NGÀY"),navy,85);
        box({80,640,920,290},str("Nội dung chính của bạn\nThêm hình ảnh hoặc thông điệp"),QColor("#FFFFFF"),muted,40);
        text({100,955,880,70},str("Tên thương hiệu · Liên hệ"),navy,25);
    }else if(id=="poster"){
        d.page={1080,1920};d.background=navy;
        shape("ellipse",{580,-180,700,700},{},teal,white);
        text({80,120,920,210},str("SỰ KIỆN"),QColor("#F5C678"),85);
        text({75,370,930,360},str("KHÔNG GIAN\nSÁNG TẠO"),white,88);
        box({80,850,920,540},str("Khu vực hình ảnh\nChèn ảnh của bạn"),QColor("#315B98"),white,42);
        text({85,1450,910,180},str("Ngày · Giờ · Địa điểm"),white,42);
        box({180,1710,720,110},str("ĐĂNG KÝ THAM GIA"),QColor("#F5C678"),navy,38);
    }else if(id=="certificate"){
        d.page={1123,794};d.background=QColor("#FFFCF5");
        shape("rect",{32,32,1059,730},{},transparent,navy,28,QColor("#B78D4C"));
        shape("rect",{48,48,1027,698},{},transparent,navy,28,QColor("#D9BC82"));
        text({120,80,883,100},str("GIẤY CHỨNG NHẬN"),navy,56);
        text({120,195,883,75},str("Trân trọng trao tặng"),muted,30);
        text({120,285,883,130},str("HỌ VÀ TÊN"),QColor("#9A6E2C"),64);
        text({130,430,863,100},str("Ghi nhận thành tích và đóng góp xuất sắc"),navy,31);
        text({100,605,430,85},str("Ngày ... tháng ... năm ..."),muted,25);
        text({620,605,390,85},str("Đại diện đơn vị"),muted,25);
    }
    return d;
}
}
