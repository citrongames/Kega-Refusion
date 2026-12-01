#include "Book.h"
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDirIterator>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSettings>
#include <cmath>
namespace PicoBook {
namespace {
constexpr qint64 MaxMap=2*1024*1024;
bool bounds(const QJsonValue& v,QRectF& out) {
    if(!v.isArray() || v.toArray().size()!=4)return false;
    auto a=v.toArray();double n[4];
    for(int i=0;i<4;++i){if(!a[i].isDouble())return false;n[i]=a[i].toDouble();if(!std::isfinite(n[i])||n[i]<0||n[i]>(i<2?1023:1024))return false;}
    if(n[2]<=n[0] || n[3]<=n[1])return false;
    out=QRectF(n[0],n[1],n[2]-n[0],n[3]-n[1]);return true;
}
bool iniBounds(QSettings& ini,const QString& group,QRectF& out) {
    QJsonArray a;for(auto k:{"raw_x_min","raw_y_min","raw_x_max","raw_y_max"}){
        bool ok=false;double v=ini.value(group+'/'+k).toDouble(&ok);if(!ok)return false;a.append(v);
    }return bounds(a,out);
}
}
Book load(const QString& zoneRoot,const QString& imageRoot,const QByteArray& sha256, const std::function<bool()>& canceled) {
    Book result;for(int i=0;i<7;++i)result.pages[i].hardware=unsigned(i);
    if(sha256.size()!=32)return result;
    const QString hex=QString::fromLatin1(sha256.toHex());QJsonObject zones;
    QDirIterator files(zoneRoot,{"*.pico-zones.json"},QDir::Files);
    unsigned fileCount=0;
    while(files.hasNext()) {
        if(canceled && canceled())return {};
        if(++fileCount>4096){result.error=QStringLiteral("Too many Pico zone files");return result;}
        files.next();const auto info=files.fileInfo();
        QFile f(info.absoluteFilePath());if(info.size()>MaxMap || !f.open(QIODevice::ReadOnly))continue;
        auto bytes=f.read(MaxMap+1);if(bytes.size()>MaxMap)continue;
        const auto doc=QJsonDocument::fromJson(bytes);if(!doc.isObject())continue;
        auto obj=doc.object();bool match=false;
        for(auto id:obj.value("rom_sha256").toArray())if(id.toString().compare(hex,Qt::CaseInsensitive)==0)match=true;
        if(!match)continue;
        if(!zones.isEmpty()){result.error=QStringLiteral("Multiple Pico zone files match this ROM");return result;}
        zones=obj;
    }
    if(!zones.isEmpty()) {
        if(zones.value("version").toInt()!=1 || zones.value("coordinate_space").toString()!=QLatin1String("raw-pen-10bit")) {
            result.error=QStringLiteral("Unsupported Pico zone format");zones={};
        } else {
            result.title=zones.value("title").toString();result.coverage=zones.value("coverage").toString();QRectF base;
            if(!bounds(zones.value("book").toObject().value("bounds"),base)) {
                result.error=QStringLiteral("Invalid Pico book bounds");zones={};
            } else {
                for(auto& page:result.pages)page.bounds=base;
                int count=0;unsigned seen=0;bool valid=zones.value("pages").isArray();
                const auto book=zones.value("book").toObject();
                if(book.contains("last_page") && (book.value("last_page").toInt(-1)<0 || book.value("last_page").toInt(-1)>6))valid=false;
                for(auto v:zones.value("pages").toArray()) {
                    if(!valid)break;
                    auto obj=v.toObject();int index=obj.value("page").toInt(-1);
                    if(index<0||index>6||(seen&(1u<<index))){valid=false;break;}seen|=1u<<index;
                    auto& page=result.pages[index];
                    if(obj.contains("bounds") && !bounds(obj.value("bounds"),page.bounds)){valid=false;break;}
                    int hardware=obj.value("hardware_page").toInt(index);
                    if(hardware<0||hardware>7){valid=false;break;}page.hardware=unsigned(hardware);
                    if(!obj.value("rectangles").isArray()){valid=false;break;}
                    for(auto rect:obj.value("rectangles").toArray()) {
                        if(++count>16384){valid=false;break;}auto z=rect.toObject();Zone zone;
                        double id=z.value("id").toDouble(-1);
                        if(!bounds(z.value("bounds"),zone.bounds)||id<0||id>4294967295.0||id!=std::floor(id)){valid=false;break;}
                        zone.id=quint32(id);page.zones.append(zone);
                    }
                    if(!valid)break;
                }
                if(!valid){result.error=QStringLiteral("Invalid Pico zone geometry");for(int i=0;i<7;++i){result.pages[i]=Page{};result.pages[i].hardware=unsigned(i);}zones={};}
                else result.zones=true;
            }
        }
    }
    // Existing image manifests remain independent of JSON zones.
    const QString dir=QDir(imageRoot).filePath(hex),manifest=QDir(dir).filePath("pack.ini");
    if(QFileInfo(manifest).isFile() && QFileInfo(manifest).size()<65536) {
        QSettings ini(manifest,QSettings::IniFormat);
        if(ini.value("pack/version").toInt()==2 && ini.value("pack/rom_sha256").toString().compare(hex,Qt::CaseInsensitive)==0) {
            if(result.title.isEmpty())result.title=ini.value("pack/title").toString();
            QRectF base;bool hasBase=iniBounds(ini,"book",base);
            for(int i=0;i<7;++i) {
                auto& page=result.pages[i];const QString group=QStringLiteral("page.%1").arg(i);
                if(hasBase)page.bounds=base;
                iniBounds(ini,group,page.bounds);
                const QString image=ini.value(group+"/image").toString();
                // No absolute filenames or traversal from user-provided manifests.
                if(!image.isEmpty() && !QDir::isAbsolutePath(image)) {
                    const auto path=QFileInfo(QDir(dir).filePath(image)).canonicalFilePath();
                    const auto root=QFileInfo(dir).canonicalFilePath()+'/';
                    if(!path.isEmpty() && path.startsWith(root)){page.image=path;result.images=true;}
                }
                const int hardware=ini.value(group+"/hardware_page",i).toInt();
                if(hardware>=0&&hardware<8)page.hardware=hardware;
            }
            result.lastPage=qBound(0,ini.value("book/last_page",6).toInt(),6);
        }
    }
    if(!zones.isEmpty()) {
        const auto book=zones.value("book").toObject();
        if(book.contains("last_page"))result.lastPage=qBound(0,book.value("last_page").toInt(6),6);
        for(auto v:zones.value("pages").toArray()) {
            auto obj=v.toObject();int i=obj.value("page").toInt(-1);
            if(i>=0&&i<7&&obj.contains("hardware_page"))result.pages[i].hardware=unsigned(obj.value("hardware_page").toInt(i));
        }
    }
    return result;
}
}
