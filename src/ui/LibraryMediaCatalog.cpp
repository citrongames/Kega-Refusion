#include "LibraryMediaCatalog.h"
#include "PackSettings.h"
#include "core/RomArchive.h"
#include "pico/Header.h"
#include "i18n/Localization.h"
#include <QCryptographicHash>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QTextDocumentFragment>
#include <QMutexLocker>
#include <array>

namespace {
constexpr int MaxRecords=50000;
constexpr qint64 MaxText=32*1024*1024;
QString systemName(const QString& s) {
    static const QHash<QString,QString> names={
        {"Mega Drive","Mega Drive"},{"Genesis","Mega Drive"},{"Sega Genesis","Mega Drive"},{"Sega - Mega Drive - Genesis","Mega Drive"},
        {"SMS","Master System"},{"Sega Master System","Master System"},{"Sega - Master System - Mark III","Master System"},
        {"GameGear","Game Gear"},{"Sega Game Gear","Game Gear"},{"Sega - Game Gear","Game Gear"},
        {"S32X","32X"},{"Sega 32X","32X"},{"Sega - 32X","32X"},
        {"MegaCD","Sega CD"},{"Sega CD","Sega CD"},{"Sega - Mega-CD - Sega CD","Sega CD"},
        {"Sega CD 32X","Sega CD"},{"Sega Pico","Sega Pico"},{"Sega - PICO","Sega Pico"},{"Sega PICO","Sega Pico"},{"Sega_-_PICO-master","Sega Pico"},
        {"SG-1000","SG-1000"},{"Sega SG-1000","SG-1000"},{"Sega - SG-1000","SG-1000"},
        {"Sega - SC-3000","SC-3000"},{"Sega SC-3000","SC-3000"},{"SC-3000","SC-3000"},
        {"Pioneer LaserActive","MegaLD"},{"Firecore","Firecore"}};
    return names.value(s);
}
QString titleKey(QString s) {
    // Only catalogued names pass here, never a user's ROM filename.
    s.remove(QRegularExpression("\\s*\\([^)]*\\)|\\s*\\[[^]]*\\]"));
    s=s.toCaseFolded().normalized(QString::NormalizationForm_D);
    if(s.endsWith(", the"))s="the "+s.chopped(5);
    s.remove(QRegularExpression("[^\\p{L}\\p{N}]"));return s;
}
QString nameKey(const QString& system,const QString& name){return system+"/"+titleKey(name);}
QString crcKey(const QString& crc,qint64 size){return crc.toLower()+"/"+QString::number(size);}
void unique(QHash<QString,QString>& map,const QString& key,const QString& value){
    auto it=map.find(key);if(it==map.end())map.insert(key,value);else if(*it!=value)*it=QString();
}
QString plain(const QString& text){
    if(!text.contains('<')&&!text.contains('&'))return text;
    return QTextDocumentFragment::fromHtml(text).toPlainText();
}
void merge(GameLibrary::Media& to,const GameLibrary::Media& from){
    for(auto field:{&GameLibrary::Media::name,&GameLibrary::Media::description,&GameLibrary::Media::cover,
        &GameLibrary::Media::snapshot,&GameLibrary::Media::year,&GameLibrary::Media::publisher,
        &GameLibrary::Media::developer,&GameLibrary::Media::genre,&GameLibrary::Media::region,&GameLibrary::Media::players})
        if((to.*field).isEmpty())to.*field=from.*field;
}
bool safeKey(const QString& s){return !s.isEmpty()&&s.size()<512&&!s.contains('/')&&!s.contains('\\')&&s!="."&&s!="..";}
template<class F> void tsv(const QString& path,const std::atomic_bool& cancel,F row){
    QFile f(path);if(!f.open(QIODevice::ReadOnly)||f.size()>MaxText)return;
    int count=0;while(!f.atEnd()&&!cancel&&++count<=MaxRecords){auto line=f.readLine(16386);if(line.size()>16384)return;
        if(line.startsWith('#'))continue;
        const auto cells=QString::fromUtf8(line).trimmed().split('\t');if(!cells.isEmpty())row(cells);
    }
}
QJsonObject mediaJson(const GameLibrary::Media& m){return {{"name",m.name},{"description",m.description},{"year",m.year},{"publisher",m.publisher},{"developer",m.developer},{"genre",m.genre},{"players",m.players}};}
GameLibrary::Media readMedia(const QJsonObject& o){GameLibrary::Media m;m.name=o["name"].toString().left(256);m.description=o["description"].toString().left(8192);m.year=o["year"].toString().left(16);m.publisher=o["publisher"].toString().left(256);m.developer=o["developer"].toString().left(256);m.genre=o["genre"].toString().left(256);m.players=o["players"].toString().left(32);return m;}
QString stamp(const QString& p){QFileInfo f(p);return QString::number(f.size())+":"+QString::number(f.lastModified().toMSecsSinceEpoch())+":"+QString::number(f.metadataChangeTime().toMSecsSinceEpoch());}
}

std::shared_ptr<LibraryMediaCatalog> LibraryMediaCatalog::load(const QStringList& roots,const QString& cachePath,
    const QString& language,const std::atomic_bool& cancel,QString& error,const QStringList& disabled){
    auto db=std::make_shared<LibraryMediaCatalog>();db->cachePath_=cachePath;
    using Source=GameLibrary::MediaSource;
    QSet<QString> disabledPaths;for(const auto& path:disabled)disabledPaths.insert(PackSettings::pathKey(path));
    const auto enabled=[&](const QString& path){return !disabledPaths.contains(PackSettings::pathKey(path));};
    for(const auto& root:roots){const QFileInfo f(root);Source source;source.path=QDir::cleanPath(f.absoluteFilePath());
        if(!f.isDir()||!f.isReadable()||f.isSymLink())source.error=Localization::text(QStringLiteral("Папка недоступна"));
        db->sources_.push_back(source);
    }
    QStringList folders,xmls,dats;QSet<QString> seen;
    // Accept an extracted GitHub ZIP, docs/, a system folder, or the common media root.
    // Do not crawl ROM directories or follow symbolic links.
    int artCount=0;
    QVector<QPair<QString,int>> pending;for(const auto& root:roots)pending.push_back({root,0});
    for(int i=0;i<pending.size()&&i<4096&&!cancel;++i){
        const auto item=pending[i];const QFileInfo info(item.first);const auto path=info.canonicalFilePath();
        if(path.isEmpty()||seen.contains(path)||info.isSymLink())continue;
        seen.insert(path);
        QDir d(path);
        QString artSystem,role,region;
        for(const auto& part:QDir::fromNativeSeparators(path).split('/')){
            const auto mapped=systemName(part);if(!mapped.isEmpty())artSystem=mapped;
            if(QStringList{"Box - Front","Box - 3D","Named_Boxarts"}.contains(part))role="cover";
            if(QStringList{"Screenshot - Gameplay","Named_Snaps","Named_Titles"}.contains(part))role="snapshot";
            if(QStringList{"North America","Europe","Japan","World"}.contains(part))region=part;
        }
        const int beforeArt=artCount;const bool artEnabled=enabled(path);
        if(!artSystem.isEmpty()&&!role.isEmpty())for(const auto& image:d.entryInfoList({"*.jpg","*.png","*.jpeg","*.webp"},QDir::Files|QDir::NoSymLinks,QDir::Name)){
            if(++artCount>MaxRecords)break;
            QString title=image.completeBaseName();title.remove(QRegularExpression("-\\d{2,3}$"));
            if(artEnabled)db->artwork_[nameKey(artSystem,title)].push_back({image.absoluteFilePath(),region,title,role=="cover"});
        }
        if(std::min(artCount,MaxRecords)>beforeArt)db->sources_.push_back({role=="cover"?Source::Covers:Source::Snapshots,path,artSystem,{},0,std::min(artCount,MaxRecords)-beforeArt,artEnabled});
        if(QFileInfo::exists(d.filePath("index.tsv"))&&QFileInfo::exists(d.filePath("gameinfo.tsv")))folders<<path;
        if(QFileInfo::exists(d.filePath("Metadata.xml")))xmls<<d.filePath("Metadata.xml");
        for(const auto& f:d.entryInfoList({"*.dat"},QDir::Files,QDir::Name))if(dats.size()<64)dats<<f.absoluteFilePath();
        if(item.second<6)for(const auto& f:d.entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks,QDir::Name)){
            if(pending.size()>=4096)break;
            pending.push_back({f.absoluteFilePath(),item.second+1});
        }
    }
    qint64 retained=0;
    for(const auto& folder:folders){if(cancel)break;QDir dir(folder);Pack pack;
        pack.system=systemName(QFileInfo(dir.absolutePath()+"/..").canonicalFilePath().section('/',-1));
        if(pack.system.isEmpty())continue;
        const bool cover=dir.dirName()=="Artwork";const bool snap=dir.dirName()=="Screenshots"||dir.dirName()=="Titles";
        if(!cover&&!snap)continue;
        if(!enabled(folder)){db->sources_.push_back({cover?Source::MisterCovers:Source::MisterSnapshots,folder,pack.system,{},0,0,false});continue;}
        tsv(dir.filePath("gameinfo.tsv"),cancel,[&](const QStringList& c){
            if(c.size()<2||!safeKey(c[0])||retained>MaxText)return;
            GameLibrary::Media m;m.name=plain(c[1]).left(256);m.year=c.value(2).left(16);m.genre=plain(c.value(3)).left(256);m.developer=plain(c.value(4)).left(256);m.players=c.value(5).left(32);
            auto image=dir.filePath(c[0]+(cover?".jpg":".png"));if(QFileInfo::exists(image))(cover?m.cover:m.snapshot)=image;
            retained+=2*(c.join("").size()+image.size());pack.games.insert(c[0],m);
        });
        auto descriptions=dir.entryList({"synopsis_*.tsv"},QDir::Files,QDir::Name);
        for(const auto& wanted:{QStringLiteral("synopsis_en.tsv"),"synopsis_"+language+".tsv"})if(descriptions.removeOne(wanted))descriptions.prepend(wanted);
        for(const auto& file:descriptions)tsv(dir.filePath(file),cancel,[&](const QStringList& c){
            if(c.size()<2||retained>MaxText)return;
            auto it=pack.games.find(c[0]);if(it==pack.games.end()||!it->description.isEmpty())return;
            it->description=plain(c[1]).left(8192);retained+=it->description.size()*2;
        });
        tsv(dir.filePath("index.tsv"),cancel,[&](const QStringList& c){
            if(c.size()<4||!pack.games.contains(c[3]))return;
            unique(pack.names,c[0].toCaseFolded(),c[3]);
            // CD pack CRCs describe the CUE text, not the actual disc. Never use them.
            if(pack.system!="Sega CD"&&QRegularExpression("^[0-9a-fA-F]{8}$").match(c[1]).hasMatch()&&c[2].toLongLong()>0)
                unique(pack.checksums,crcKey(c[1],c[2].toLongLong()),c[3]);
        });
        int images=0;for(const auto& game:pack.games)if(!game.cover.isEmpty()||!game.snapshot.isEmpty())++images;
        db->sources_.push_back({cover?Source::MisterCovers:Source::MisterSnapshots,folder,pack.system,{},int(pack.games.size()),images});
        db->packs_.push_back(std::move(pack));
    }
    // Standard libretro/No-Intro/Redump clrmamepro DATs provide stronger hashes,
    // canonical release names and first-data-track identification for CDs.
    // Keep shipped catalogs separate from the user's media folder. A custom
    // folder can move, be empty or be a read-only Android document tree.
    const QDir shipped(PackSettings::bundledRoot());
    for(const auto& file:shipped.entryList({"*.dat"},QDir::Files|QDir::NoSymLinks,QDir::Name)){
        if(dats.size()>=128)break;
        const auto path=shipped.filePath(file);
        if(!dats.contains(path))dats<<path;
    }
    const QRegularExpression sha1("^[0-9A-Fa-f]{40}$");
    db->hasUserIndex_=!db->packs_.isEmpty();
    for(const auto& path:dats){if(cancel)break;QFile f(path);
        const bool bundled=PackSettings::bundled(path);
        db->sources_.push_back({Source::Identification,path,{},{},0,0,enabled(path)});auto& source=db->sources_.last();
        if(!f.open(QIODevice::ReadOnly)||f.size()>MaxText){source.error=Localization::text(QStringLiteral("Не удалось прочитать файл"));continue;}
        QString system,name,region;bool game=false;
        const QRegularExpression field("([a-z0-9_]+)\\s+(?:\"([^\"]*)\"|([^\\s()]+))");
        while(!f.atEnd()&&!cancel&&db->releases_.size()<MaxRecords){auto bytes=f.readLine(16386);if(bytes.size()>16384)break;const auto line=QString::fromUtf8(bytes).trimmed();
            if(line=="game ("){game=true;name.clear();region.clear();continue;}
            if(line==")"){game=false;continue;}
            QHash<QString,QString> values;auto matches=field.globalMatch(line);while(matches.hasNext()){auto m=matches.next();values[m.captured(1)]=m.captured(2).isNull()?m.captured(3):m.captured(2);}
            if(!game&&values.contains("name"))system=systemName(values["name"]);
            if(!source.enabled&&!system.isEmpty()){source.system=system;break;}
            if(!game||system.isEmpty())continue;
            if(line.startsWith("name "))name=values["name"].left(512);
            if(line.startsWith("region "))region=values["region"].left(64);
            if(line.startsWith("rom (")&&!name.isEmpty()&&sha1.match(values["sha1"]).hasMatch()){
                ++source.records;source.system=system;
                if(!bundled)db->hasUserIndex_=true;
                Release release{name,system,region,values["size"].toLongLong(),bundled};
                const auto hash=values["sha1"].toLower();
                auto old=db->releases_.find(hash);
                if(old==db->releases_.end())db->releases_.insert(hash,release);
                else if(old->bundled!=bundled){
                    // User DATs override only the hashes they actually contain.
                    if(!bundled)*old=release;
                }else if(old->name!=name||old->system!=system||old->size!=release.size)
                    *old=Release{{},{},{},0,bundled};
                else if(old->region!=region)old->region.clear();
            }
        }
    }
    for(const auto& path:xmls.mid(0,8)){if(cancel)break;
        db->sources_.push_back({Source::Metadata,path,{},{},0,0,enabled(path)});auto& source=db->sources_.last();
        if(!source.enabled)continue;
        const auto cache=cachePath+".launchbox-"+QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex().left(16));
        const QString revision=stamp(path);QFile cached(cache);bool loaded=false;
        if(cached.open(QIODevice::ReadOnly)&&cached.size()<=MaxText){const auto obj=QJsonDocument::fromJson(cached.readAll()).object();
            if(obj["stamp"].toString()==revision){
                const auto games=obj["games"].toObject(),names=obj["names"].toObject();
                for(auto it=games.begin();it!=games.end();++it)db->launchbox_.insert(it.key(),readMedia(it.value().toObject()));
                for(auto it=names.begin();it!=names.end();++it)unique(db->launchboxNames_,it.key(),it.value().toString());
                source.records=games.size();loaded=true;
            }
        }
        if(loaded)continue;
        QFile f(path);if(!f.open(QIODevice::ReadOnly)||f.size()>768ll*1024*1024){source.error=Localization::text(QStringLiteral("Не удалось прочитать файл"));continue;}
        QXmlStreamReader xml(&f);xml.setEntityExpansionLimit(0);QHash<QString,QString> systems;QHash<QString,GameLibrary::Media> games;QHash<QString,QString> names;
        QVector<QPair<QString,QString>> aliases;
        while(!xml.atEnd()&&!cancel){xml.readNext();if(xml.isDTD()){xml.raiseError("DTD is not supported");break;}
            if(!xml.isStartElement())continue;
            if(xml.name()==QStringLiteral("GameImage")){xml.skipCurrentElement();continue;}
            if(xml.name()!=QStringLiteral("Game")&&xml.name()!=QStringLiteral("GameAlternateName"))continue;
            const bool alternate=xml.name()==QStringLiteral("GameAlternateName");QHash<QString,QString> fields;
            while(xml.readNextStartElement()){
                const auto key=xml.name().toString();
                if(QStringList{"Name","Platform","DatabaseID","Overview","ReleaseDate","ReleaseYear","Developer","Publisher","Genres","MaxPlayers","AlternateName"}.contains(key))fields[key]=xml.readElementText().left(8192);else xml.skipCurrentElement();
            }
            const auto id=fields["DatabaseID"];if(id.isEmpty())continue;
            if(alternate){if(systems.contains(id)&&aliases.size()<MaxRecords)aliases.push_back({id,fields["AlternateName"]});continue;}
            const auto system=systemName(fields["Platform"]);if(system.isEmpty()||games.size()>=MaxRecords)continue;
            GameLibrary::Media m;m.name=fields["Name"].left(256);m.description=plain(fields["Overview"]).left(8192);m.year=fields.value("ReleaseYear",fields["ReleaseDate"].left(4));m.developer=fields["Developer"].left(256);m.publisher=fields["Publisher"].left(256);m.genre=fields["Genres"].left(256);m.players=fields["MaxPlayers"].left(32);
            retained+=m.description.size()*2;if(retained>MaxText)break;
            games.insert(id,m);systems[id]=system;unique(names,nameKey(system,m.name),id);
        }
        if(cancel)break;
        if(xml.hasError()){error=Localization::text(QStringLiteral("Повреждена локальная база LaunchBox: %1")).arg(xml.errorString());source.error=error;continue;}
        for(const auto& alias:aliases)if(systems.contains(alias.first))unique(names,nameKey(systems[alias.first],alias.second),alias.first);
        source.records=games.size();
        QJsonObject jsonGames,jsonNames;for(auto it=games.begin();it!=games.end();++it){db->launchbox_.insert(it.key(),it.value());jsonGames.insert(it.key(),mediaJson(it.value()));}
        for(auto it=names.begin();it!=names.end();++it){unique(db->launchboxNames_,it.key(),it.value());jsonNames.insert(it.key(),it.value());}
        const auto bytes=QJsonDocument(QJsonObject{{"stamp",revision},{"games",jsonGames},{"names",jsonNames}}).toJson(QJsonDocument::Compact);
        QDir().mkpath(QFileInfo(cache).absolutePath());QSaveFile save(cache);if(bytes.size()<=MaxText&&save.open(QIODevice::WriteOnly)&&save.write(bytes)==bytes.size())save.commit();
    }
    QFile cached(cachePath);if(!cancel&&cached.open(QIODevice::ReadOnly)&&cached.size()<=16*1024*1024){const auto entries=QJsonDocument::fromJson(cached.readAll()).object();
        for(auto it=entries.begin();it!=entries.end()&&db->hashes_.size()<MaxRecords;++it){const auto o=it.value().toObject();const auto sha=o["sha1"].toString();
            if(!QRegularExpression("^[0-9a-f]{40}$").match(sha).hasMatch())continue;
            db->hashes_.insert(it.key(),{o["stamp"].toString(),{sha,o["crc"].toString(),qint64(o["size"].toDouble()),o["system"].toString()}});
        }
    }
    // Keep only caches belonging to the currently connected metadata sources.
    if(!cancel){
        QSet<QString> active;
        for(const auto& path:xmls.mid(0,8))active.insert(QFileInfo(cachePath+".launchbox-"+QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex().left(16))).fileName());
        QDir dir(QFileInfo(cachePath).absolutePath());const auto prefix=QFileInfo(cachePath).fileName()+".launchbox-";
        for(const auto& name:dir.entryList({prefix+"*"},QDir::Files|QDir::NoSymLinks))
            if(name.size()==prefix.size()+16&&!active.contains(name))dir.remove(name);
    }
    return db;
}

// Called on the import worker before publishing the catalog. Rebuild the
// region hints from existing fingerprints and the currently enabled DATs.
// No directory traversal, image decoding or ROM reads for unselected rows.
QHash<QString,QString> LibraryMediaCatalog::cachedRegions() const {
    QHash<QString,QString> regions;
    if(releases_.isEmpty())return regions;
    for(auto it=hashes_.cbegin();it!=hashes_.cend();++it){
        const auto release=releases_.constFind(it->value.sha1);
        if(release!=releases_.cend() && release->size==it->value.size && !release->region.isEmpty())
            regions.insert(it.key(),release->region);
    }
    return regions;
}

GameLibrary::Media LibraryMediaCatalog::lookup(const Fingerprint& hash,const QString& system)const{
    GameLibrary::Media result;auto release=releases_.value(hash.sha1);
    if(release.size!=hash.size)release={};
    const auto resolvedSystem=release.name.isEmpty()?system:release.system;
    QString canonical=release.name;
    for(const auto& pack:packs_){if(pack.system!=resolvedSystem)continue;QString key;
        if(!release.name.isEmpty())key=pack.names.value(release.name.toCaseFolded());
        if(key.isEmpty())key=pack.checksums.value(crcKey(hash.crc,hash.size));
        if(key.isEmpty())continue;
        const auto data=pack.games.value(key);merge(result,data);if(canonical.isEmpty())canonical=data.name;
    }
    if(!canonical.isEmpty()){
        QString id=launchboxNames_.value(nameKey(resolvedSystem,canonical));
        if(id.isEmpty())for(const auto& alias:canonical.split(" ~ ")){const auto next=launchboxNames_.value(nameKey(resolvedSystem,alias));if(!next.isEmpty()){if(!id.isEmpty()&&id!=next){id.clear();break;}id=next;}}
        if(!id.isEmpty()){
            const auto details=launchbox_.value(id);
            merge(result,details);
            // Prefer a full database overview; artwork packs remain the fallback.
            if(!details.description.trimmed().isEmpty())result.description=details.description;
        }
        if(result.name.isEmpty())result.name=canonical;
        QStringList names{canonical,result.name};names+=canonical.split(" ~ ");
        for(const auto& name:names){const auto candidates=artwork_.value(nameKey(resolvedSystem,name));
            for(bool cover:{true,false}){
                auto& field=cover?result.cover:result.snapshot;if(!field.isEmpty())continue;
                int score=-1;QString selected;
                for(const auto& image:candidates){if(image.cover!=cover)continue;int rank=image.path.contains("/Box - Front/")?20:0;
                    if(image.title.compare(canonical,Qt::CaseInsensitive)==0)rank+=100;
                    else if(image.title.contains("(Beta",Qt::CaseInsensitive)||image.title.contains("(Proto",Qt::CaseInsensitive))continue;
                    if(image.region.isEmpty()||image.region=="World")rank+=1;
                    if(image.region==release.region||(image.region=="North America"&&release.region.contains("USA")))rank+=2;
                    if(!release.region.isEmpty()&&image.title.contains("("+release.region+")",Qt::CaseInsensitive))rank+=5;
                    if(rank>score){selected=image.path;score=rank;}
                }
                field=selected;
            }
        }
    }
    result.region=release.region;return result;
}

namespace {
quint32 crcUpdate(quint32 crc,const QByteArray& data){
    static const auto table=[] {std::array<quint32,256> t{};for(unsigned i=0;i<256;++i){quint32 c=i;for(int b=0;b<8;++b)c=(c>>1)^((c&1)?0xedb88320u:0);t[i]=c;}return t;}();
    for(auto byte:data)crc=table[(crc^quint8(byte))&255]^(crc>>8);
    return crc;
}
struct Source {QString file; qint64 offset=0,length=-1; QString stamp,payloadStamp,system; QByteArray bytes; bool valid=false;};
Source sourceFor(const QString& path,const std::atomic_bool& cancel){
    Source s;QFileInfo f(path);s.file=path;s.stamp=stamp(path);s.payloadStamp=s.stamp;const auto ext=f.suffix().toLower();
    if(ext=="krs"||ext=="mmi")return s;
    if(ext=="m3u"){
        QFile list(path);if(!list.open(QIODevice::ReadOnly)||list.size()>65536)return s;
        while(!list.atEnd()&&!cancel){const auto name=QString::fromUtf8(list.readLine()).trimmed();if(name.isEmpty()||name.startsWith('#'))continue;
            const auto suffix=QFileInfo(name).suffix().toLower();if(!QStringList{"cue","iso","chd"}.contains(suffix))return s;
            auto child=sourceFor(QDir(f.absolutePath()).filePath(name),cancel);
            child.stamp=s.stamp+"|playlist|"+child.stamp;return child;
        }return s;
    }
    if(RomArchive::isArchive(path)){
        QString error;RomArchive::Entry entry;
        // A multi-ROM archive has no single game identity. Never choose a random member.
        s.bytes=RomArchive::singleCartridge(path,entry,cancel,&error);
        if(s.bytes.isEmpty()||cancel)return s;
        const auto suffix=QFileInfo(entry.name).suffix().toLower();
        if(suffix=="smd"&&s.bytes.size()>512&&(s.bytes.size()-512)%16384==0){
            QByteArray decoded(s.bytes.size()-512,Qt::Uninitialized);
            for(qsizetype offset=0;offset<decoded.size();offset+=16384)for(int i=0;i<8192;++i){decoded[offset+2*i]=s.bytes[512+offset+i+8192];decoded[offset+2*i+1]=s.bytes[512+offset+i];}
            s.bytes=std::move(decoded);
        }else if(QStringList{"sms","gg","sg"}.contains(suffix)&&s.bytes.size()%16384==512)s.bytes.remove(0,512);
        s.system=GameLibrary::systemFor(entry.name);
        if(s.system=="Mega Drive"&&s.bytes.size()>=512){
            if(kr_pico_header(s.bytes.constData()+256))s.system="Sega Pico";
            else if(s.bytes.mid(256,16).contains("32X"))s.system="32X";
        }
        s.valid=!s.bytes.isEmpty();return s;
    }
    if(ext=="cue"){
        QFile cue(path);if(!cue.open(QIODevice::ReadOnly)||cue.size()>1024*1024)return s;
        const auto text=QString::fromUtf8(cue.readAll());
        QString currentFile,dataFile;bool data=false,seenData=false;int sectorSize=2352;
        const QRegularExpression fileRx("^FILE\\s+(?:\"([^\"]+)\"|(\\S+))\\s+",QRegularExpression::CaseInsensitiveOption);
        const QRegularExpression trackRx("^TRACK\\s+(\\d+)\\s+(\\S+)",QRegularExpression::CaseInsensitiveOption);
        const QRegularExpression indexRx("^INDEX\\s+(?:00|01)\\s+(\\d+):(\\d+):(\\d+)",QRegularExpression::CaseInsensitiveOption);
        for(const auto& raw:text.split('\n')){
            auto line=raw.trimmed();auto m=fileRx.match(line);if(m.hasMatch()){currentFile=QDir(f.absolutePath()).filePath(m.captured(1).isEmpty()?m.captured(2):m.captured(1));continue;}
            m=trackRx.match(line);if(m.hasMatch()){
                data=m.captured(1).toInt()==1&&m.captured(2).startsWith("MODE1/",Qt::CaseInsensitive);
                if(data){seenData=true;dataFile=currentFile;sectorSize=m.captured(2).section('/',1).toInt();}
                continue;
            }
            m=indexRx.match(line);if(seenData&&!data&&currentFile==dataFile&&m.hasMatch()){
                s.length=((m.captured(1).toLongLong()*60+m.captured(2).toLongLong())*75+m.captured(3).toLongLong())*sectorSize;break;
            }
        }
        if(dataFile.isEmpty()||(sectorSize!=2048&&sectorSize!=2352))return s;
        s.file=dataFile;s.payloadStamp=stamp(dataFile);s.stamp+="|"+GameLibrary::identity(dataFile)+"|"+stamp(dataFile);
    }
    QFile input(s.file);if(!input.open(QIODevice::ReadOnly))return s;
    if(ext=="chd"){
        // CHD v5's logical data SHA1 survives renaming/recompression. This is
        // useful for manual overrides, not a Redump per-track hash.
        const auto header=input.read(124);
        if(header.size()!=124||header.left(8)!="MComprHD"||header.mid(12,4)!=QByteArray::fromHex("00000005"))return s;
        s.bytes="CHD logical media:"+header.mid(64,20);s.valid=header.mid(64,20)!=QByteArray(20,'\0');return s;
    }
    if(s.length<0)s.length=input.size();
    if(s.length<=0||s.length>1024ll*1024*1024||s.length>input.size())return s;
    // Copier headers/interleaving are storage formats, not part of game identity.
    if(ext=="smd"&&input.size()>512&&(input.size()-512)%16384==0&&input.size()<=128*1024*1024){
        input.seek(512);s.bytes.reserve(int(input.size()-512));while(!input.atEnd()&&!cancel){auto block=input.read(16384);if(block.size()!=16384)return Source{};
            QByteArray decoded(16384,Qt::Uninitialized);for(int i=0;i<8192;++i){decoded[2*i]=block[i+8192];decoded[2*i+1]=block[i];}s.bytes+=decoded;}
    }else if((ext=="sms"||ext=="gg"||ext=="sg")&&s.length%16384==512){s.offset=512;s.length-=512;}
    s.valid=!cancel;return s;
}
}
LibraryMediaCatalog::Result LibraryMediaCatalog::resolve(const QString& path,const QString& system,const std::atomic_bool& cancel){
    Result result;
    if(cancel)return result;
    const auto key=GameLibrary::identity(path);
    // Avoid re-extracting archives or deinterleaving SMD data on a cache hit.
    if(!QStringList{"cue","m3u"}.contains(QFileInfo(path).suffix().toLower())){
        const auto revision=stamp(path);QMutexLocker lock(&mutex_);const auto it=hashes_.constFind(key);
        if(it!=hashes_.cend()&&it->stamp==revision){result.contentId="sha1:"+it->value.sha1;result.media=lookup(it->value,it->value.system.isEmpty()?system:it->value.system);return result;}
    }
    auto source=sourceFor(path,cancel);if(!source.valid||cancel)return result;
    Fingerprint hash;
    {QMutexLocker lock(&mutex_);auto it=hashes_.constFind(key);if(it!=hashes_.cend()&&it->stamp==source.stamp)hash=it->value;}
    if(hash.sha1.isEmpty()){
        QCryptographicHash sha(QCryptographicHash::Sha1);quint32 crc=0xffffffffu;
        if(!source.bytes.isEmpty()){sha.addData(source.bytes);crc=crcUpdate(crc,source.bytes);hash.size=source.bytes.size();}
        else{
            QFile f(source.file);if(!f.open(QIODevice::ReadOnly)||!f.seek(source.offset))return result;
            qint64 remaining=source.length;while(remaining>0&&!cancel){const auto bytes=f.read(std::min(remaining,qint64(1024*1024)));if(bytes.isEmpty())return result;
                sha.addData(bytes);crc=crcUpdate(crc,bytes);remaining-=bytes.size();}
            if(cancel)return result;
            hash.size=source.length;
        }
        if(cancel||stamp(path)!=source.stamp.section('|',0,0)||stamp(source.file)!=source.payloadStamp)return result;
        hash.system=source.system;
        hash.sha1=QString::fromLatin1(sha.result().toHex());hash.crc=QString("%1").arg(crc^0xffffffffu,8,16,QChar('0'));
        {QMutexLocker lock(&mutex_);if(hashes_.size()>=MaxRecords&&!hashes_.contains(key))hashes_.erase(hashes_.begin());hashes_.insert(key,{source.stamp,hash});dirty_=true;}
    }
    result.contentId="sha1:"+hash.sha1;result.media=lookup(hash,hash.system.isEmpty()?system:hash.system);return result;
}
void LibraryMediaCatalog::flush(){
    QMutexLocker lock(&mutex_);const auto now=QDateTime::currentMSecsSinceEpoch();if(!dirty_||now-flushed_<2000)return;
    QJsonObject rows;for(auto it=hashes_.cbegin();it!=hashes_.cend();++it){const auto& h=it->value;rows.insert(it.key(),QJsonObject{{"stamp",it->stamp},{"sha1",h.sha1},{"crc",h.crc},{"size",double(h.size)},{"system",h.system}});}
    const auto bytes=QJsonDocument(rows).toJson(QJsonDocument::Compact);if(bytes.size()>16*1024*1024)return;
    QDir().mkpath(QFileInfo(cachePath_).absolutePath());QSaveFile file(cachePath_);
    if(file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit()){dirty_=false;flushed_=now;}
}
