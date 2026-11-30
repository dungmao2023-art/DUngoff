// SPDX-License-Identifier: MPL-2.0
// Offline player launcher: serves ONLY the packaged static web assets.
// Explicit desktop handoff serves only a bounded in-memory snapshot at a random local URL.
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>
#include <QUrl>
#include <QVBoxLayout>
#include <QVariant>
#include <QWidget>

static QByteArray mime(const QString& path){
    const auto ext=QFileInfo(path).suffix().toLower();
    if(ext=="html")return "text/html; charset=utf-8";
    if(ext=="js"||ext=="mjs")return "text/javascript; charset=utf-8";
    if(ext=="css")return "text/css; charset=utf-8";
    if(ext=="wasm")return "application/wasm";
    if(ext=="json")return "application/json";
    if(ext=="svg")return "image/svg+xml";
    if(ext=="png")return "image/png";
    if(ext=="webp")return "image/webp";
    if(ext=="woff2")return "font/woff2";
    if(ext=="woff")return "font/woff";
    return "application/octet-stream";
}

int main(int argc,char** argv){
    QApplication app(argc,argv);
    const QString root=QFileInfo(QCoreApplication::applicationDirPath()+"/web").canonicalFilePath();
    if(root.isEmpty()||!QFileInfo::exists(root+"/index.html")){
        QMessageBox::critical(nullptr,"Dũng Office","Thiếu thư mục web của player. Hãy giải nén đầy đủ gói thử nghiệm.");
        return 1;
    }
    // Explicit command-line handoff from Dũng Office. Snapshot bytes into
    // memory once; no HTTP parameter can select a filesystem path.
    const auto args=app.arguments();
    const int handoff=args.indexOf("--document");
    QByteArray document;
    int startSlide=0;
    if(handoff>=0){
        if(handoff+1>=args.size())return 2;
        const QFileInfo info(args[handoff+1]);
        QFile file(info.absoluteFilePath());
        if(!info.isFile()||info.suffix().compare("pptx",Qt::CaseInsensitive)!=0||
           !file.open(QIODevice::ReadOnly)||file.size()<=0||file.size()>128LL*1024*1024){
            QMessageBox::critical(nullptr,"Dũng Office","Không đọc được bản PPTX chuyển sang player (tối đa 128 MiB).");return 2;
        }
        const auto size=file.size();
        document=file.read(size);
        if(document.size()!=size||!document.startsWith("PK")){
            QMessageBox::critical(nullptr,"Dũng Office","Bản PPTX chuyển sang player không hợp lệ.");return 2;
        }
        const int start=args.indexOf("--slide");
        bool ok=false;
        if(start>=0&&start+1<args.size())startSlide=args[start+1].toInt(&ok);
        if(!ok||startSlide<0)startSlide=0;
    }
    QWidget window;
    window.setWindowTitle("Dũng Office · Player thử nghiệm");
    auto* layout=new QVBoxLayout(&window);
    auto* label=new QLabel("Trình chiếu PPTX offline bằng trình duyệt có sẵn.\nChọn tệp PPTX trong trang vừa mở.\nGiữ cửa sổ này mở khi trình chiếu; đóng để dừng player.");
    label->setWordWrap(true);layout->addWidget(label);
    auto* open=new QPushButton("Mở player");layout->addWidget(open);
    auto* stop=new QPushButton("Đóng player");layout->addWidget(stop);
    QTcpServer server;
    server.setMaxPendingConnections(16);
    if(!server.listen(QHostAddress::LocalHost,0)){
        QMessageBox::critical(nullptr,"Dũng Office","Không mở được cổng nội bộ.");return 1;
    }
    const QByteArray host="127.0.0.1:"+QByteArray::number(server.serverPort());
    const QByteArray prefix="/"+QUuid::createUuid().toString(QUuid::Id128).toLatin1()+"/";
    const QUrl url=QUrl::fromEncoded("http://"+host+prefix+
        (document.isEmpty()?QByteArray():QByteArray("?autoload=1&slide=")+QByteArray::number(startSlide)));
    QObject::connect(&server,&QTcpServer::newConnection,&window,[&]{
        while(auto* socket=server.nextPendingConnection()){
            socket->setReadBufferSize(16384);
            QObject::connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            QTimer::singleShot(15000,socket,[socket]{socket->abort();});
            auto read=[socket,host,prefix,root,&document]{
                if(socket->property("handled").toBool())return;
                QByteArray data=socket->property("request").toByteArray()+socket->readAll();
                if(data.size()>16384){socket->abort();return;}
                if(!data.contains("\r\n\r\n")){socket->setProperty("request",data);return;}
                socket->setProperty("handled",true);socket->setProperty("request",QVariant());
                auto reply=[socket](const QByteArray& status,const QByteArray& type,const QByteArray& body){
                    const QByteArray headers="HTTP/1.1 "+status+"\r\nContent-Type: "+type+
                       "\r\nContent-Length: "+QByteArray::number(body.size())+
                       "\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\nCross-Origin-Resource-Policy: same-origin\r\nX-Frame-Options: DENY\r\n\r\n";
                    socket->write(headers);socket->write(body);socket->disconnectFromHost();
                };
                const auto lines=data.left(data.indexOf("\r\n\r\n")).split('\n');
                const auto req=lines.value(0).trimmed().split(' ');
                bool validHost=false,foreign=false,sameOrigin=false;
                for(int i=1;i<lines.size();++i){
                    const auto l=lines[i].trimmed();const auto colon=l.indexOf(':');
                    if(colon<0)continue;
                    const auto key=l.left(colon).toLower(),val=l.mid(colon+1).trimmed();
                    if(key=="host")validHost=(val==host);
                    if(key=="sec-fetch-site"){
                        foreign=(val=="cross-site");
                        sameOrigin=(val=="same-origin");
                    }
                }
                if(req.size()!=3||req[0]!="GET"||!validHost||foreign||!req[1].startsWith(prefix)){
                    reply("403 Forbidden","text/plain",{});return;
                }
                auto raw=req[1].mid(prefix.size()).split('?').value(0);
                if(raw=="document.pptx"){
                    if(!sameOrigin||document.isEmpty()){
                        reply("403 Forbidden","text/plain",{});return;
                    }
                    reply("200 OK","application/vnd.openxmlformats-officedocument.presentationml.presentation",document);
                    return;
                }
                if(raw.isEmpty())raw="index.html";
                // Vite uses relative asset names; no encoded paths, arbitrary
                // filesystem paths, symlinks outside root or directory listings.
                for(char c:raw)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||
                   (c>='0'&&c<='9')||c=='/'||c=='-'||c=='_'||c=='.')){
                    reply("403 Forbidden","text/plain",{});return;
                }
                if(raw.startsWith('/')||raw.split('/').contains("..")){
                    reply("403 Forbidden","text/plain",{});return;
                }
                const auto path=QFileInfo(root+"/"+QString::fromLatin1(raw)).canonicalFilePath();
                if(path.isEmpty()||!path.startsWith(root+"/")||!QFileInfo(path).isFile()){
                    reply("404 Not Found","text/plain",{});return;
                }
                QFile f(path);
                if(!f.open(QIODevice::ReadOnly)||f.size()>32LL*1024*1024){
                    reply("404 Not Found","text/plain",{});return;
                }
                reply("200 OK",mime(path),f.readAll());
            };
            QObject::connect(socket,&QTcpSocket::readyRead,socket,read);
            if(socket->bytesAvailable())read();
        }
    });
    QObject::connect(open,&QPushButton::clicked,&window,[&]{
        if(!QDesktopServices::openUrl(url))QMessageBox::warning(&window,"Dũng Office","Không mở được trình duyệt mặc định.");
    });
    QObject::connect(stop,&QPushButton::clicked,&window,&QWidget::close);
    window.resize(420,160);window.show();
    const int qa=args.indexOf("--qa-url-file");
    if(qa>=0){
        if(qa+1>=args.size())return 2;
        QFile report(args[qa+1]);
        if(!report.open(QIODevice::WriteOnly|QIODevice::NewOnly))return 2;
        const auto value=url.toEncoded();
        if(report.write(value)!=value.size())return 2;
        report.close();
    }else QTimer::singleShot(0,open,&QPushButton::click);
    return app.exec();
}
