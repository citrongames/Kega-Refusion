#include "GamepadKeyboardLayouts.h"
#include <QGuiApplication>
#include <QInputMethod>
#include <QLocale>
#include <QLibrary>
#include <QSettings>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QThread>
#include <atomic>
#include <algorithm>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
namespace {
// Physical PC key positions, corresponding to the four printable rows.
constexpr unsigned scans[]={0x29,2,3,4,5,6,7,8,9,10,11,12,13,
    0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1a,0x1b,0x2b,
    0x1e,0x1f,0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x28,
    0x2c,0x2d,0x2e,0x2f,0x30,0x31,0x32,0x33,0x34,0x35,0x56};
#ifdef Q_OS_WIN
QVector<GamepadKeyboardLayouts::Layout> discoverLayouts(quintptr preferred) {
    QVector<GamepadKeyboardLayouts::Layout> result;
    const int count=std::clamp(GetKeyboardLayoutList(0,nullptr),0,64);
    if(!count)return result;
    QVector<HKL> handles(count);const int available=GetKeyboardLayoutList(count,handles.data());
    for(int n=0;n<available;++n){
        const HKL layout=handles[n];WCHAR name[LOCALE_NAME_MAX_LENGTH]{};
        LCIDToLocaleName(LOWORD(quintptr(layout)),name,LOCALE_NAME_MAX_LENGTH,0);
        GamepadKeyboardLayouts::Layout out;out.name=QString::fromWCharArray(name);
        if(out.name.isEmpty())out.name=QString::number(LOWORD(quintptr(layout)),16);
        QVector<QString>* levels[]={&out.normal,&out.shift,&out.altGr,&out.shiftAltGr};
        for(int level=0;level<4;++level)for(const auto scan:scans){
            BYTE state[256]{};if(level&1)state[VK_SHIFT]=0x80;
            if(level&2){state[VK_CONTROL]=state[VK_MENU]=state[VK_RMENU]=0x80;}
            const UINT vk=MapVirtualKeyExW(scan,MAPVK_VSC_TO_VK_EX,layout);
            WCHAR text[16]{};
            // Win10 1607+: bit 2 explicitly prevents modification of the real
            // keyboard/dead-key state. Negative counts expose a spacing accent.
            const int length=ToUnicodeEx(vk,scan,state,text,16,4,layout);
            QString value=QString::fromWCharArray(text,std::min(16,std::abs(length)));
            if(value.isEmpty()||!value.front().isPrint())value.clear();
            levels[level]->push_back(value);
        }
        if(quintptr(layout)==preferred)result.prepend(out);else result.push_back(out);
    }
    return result;
}
#else
// Load an already-present system library dynamically, preserving the existing
// minimum Linux runtime/development package requirements.
struct xkb_context;struct xkb_keymap;
struct XkbNames {const char* rules;const char* model;const char* layout;const char* variant;const char* options;};
struct LayoutNames {QString rules="evdev",model="pc105",layouts,variants,options;};
LayoutNames sourceNames(){
    LayoutNames names;
    names.layouts=qEnvironmentVariable("XKB_DEFAULT_LAYOUT");names.variants=qEnvironmentVariable("XKB_DEFAULT_VARIANT");
    if(!names.layouts.isEmpty())return names;
    const auto desktop=qEnvironmentVariable("XDG_CURRENT_DESKTOP");
    if(desktop.contains("KDE",Qt::CaseInsensitive)){
        QSettings settings(QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)).filePath("kxkbrc"),QSettings::IniFormat);
        if(settings.value("Layout/Use",true).toBool()){
            names.layouts=settings.value("Layout/LayoutList").toStringList().join(',');
            names.variants=settings.value("Layout/VariantList").toStringList().join(',');
        }
        if(!names.layouts.isEmpty())return names;
    }
    if(desktop.contains("GNOME",Qt::CaseInsensitive)||desktop.contains("Unity",Qt::CaseInsensitive)){
        QProcess process;process.start("gsettings",{"get","org.gnome.desktop.input-sources","sources"});
        if(process.waitForFinished(300)){
            const auto text=QString::fromUtf8(process.readAllStandardOutput());
            auto matches=QRegularExpression("\\('xkb',\\s*'([^']+)'\\)").globalMatch(text);
            QStringList layouts,variants;
            while(matches.hasNext()&&layouts.size()<32){const auto name=matches.next().captured(1);layouts<<name.section('+',0,0);variants<<name.section('+',1,1);}
            names.layouts=layouts.join(',');names.variants=variants.join(',');
        }else{process.kill();process.waitForFinished(100);}
        if(!names.layouts.isEmpty())return names;
    }
    if(!qEnvironmentVariableIsEmpty("DISPLAY")){
        QLibrary x11("X11",6);
        auto open=reinterpret_cast<void*(*)(const char*)>(x11.resolve("XOpenDisplay"));
        auto close=reinterpret_cast<int(*)(void*)>(x11.resolve("XCloseDisplay"));
        auto root=reinterpret_cast<unsigned long(*)(void*)>(x11.resolve("XDefaultRootWindow"));
        auto atom=reinterpret_cast<unsigned long(*)(void*,const char*,int)>(x11.resolve("XInternAtom"));
        auto get=reinterpret_cast<int(*)(void*,unsigned long,unsigned long,long,long,int,unsigned long,unsigned long*,int*,unsigned long*,unsigned long*,unsigned char**)>(x11.resolve("XGetWindowProperty"));
        auto free=reinterpret_cast<int(*)(void*)>(x11.resolve("XFree"));
        if(open&&close&&root&&atom&&get&&free)if(void* display=open(nullptr)){
            unsigned long type=0,count=0,remaining=0;int format=0;unsigned char* value=nullptr;
            const auto property=atom(display,"_XKB_RULES_NAMES",1);
            if(property && !get(display,root(display),property,0,4096,0,0,&type,&format,&count,&remaining,&value)&&format==8&&value){
                const auto fields=QByteArray(reinterpret_cast<char*>(value),int(count)).split('\0');
                if(fields.size()>=5){names.rules=fields[0];names.model=fields[1];names.layouts=fields[2];names.variants=fields[3];names.options=fields[4];}
            }
            if(value)free(value);
            close(display);
        }
        if(!names.layouts.isEmpty())return names;
    }
    QFile system("/etc/default/keyboard");
    if(system.open(QIODevice::ReadOnly)&&system.size()<65536){
        const auto text=QString::fromUtf8(system.readAll());
        auto read=[&](const QString& field){auto m=QRegularExpression("(?m)^"+field+"=[\\\"']?([^\\\"'\\r\\n]*)").match(text);return m.captured(1).trimmed();};
        names.layouts=read("XKBLAYOUT");names.variants=read("XKBVARIANT");names.options=read("XKBOPTIONS");
    }
    return names;
}
QVector<GamepadKeyboardLayouts::Layout> discoverLayouts(quintptr) {
    QVector<GamepadKeyboardLayouts::Layout> result;
    const auto names=sourceNames();if(names.layouts.isEmpty())return result;
    QLibrary library("xkbcommon",0);
    auto create=reinterpret_cast<xkb_context*(*)(int)>(library.resolve("xkb_context_new"));
    auto destroy=reinterpret_cast<void(*)(xkb_context*)>(library.resolve("xkb_context_unref"));
    auto compile=reinterpret_cast<xkb_keymap*(*)(xkb_context*,const XkbNames*,int)>(library.resolve("xkb_keymap_new_from_names"));
    auto release=reinterpret_cast<void(*)(xkb_keymap*)>(library.resolve("xkb_keymap_unref"));
    auto symbols=reinterpret_cast<int(*)(xkb_keymap*,uint32_t,uint32_t,uint32_t,const uint32_t**)>(library.resolve("xkb_keymap_key_get_syms_by_level"));
    auto utf8=reinterpret_cast<int(*)(uint32_t,char*,size_t)>(library.resolve("xkb_keysym_to_utf8"));
    if(!create||!destroy||!compile||!release||!symbols||!utf8)return result;
    auto* context=create(0);if(!context)return result;
    const auto layouts=names.layouts.split(',');const auto variants=names.variants.split(',');
    const auto rules=names.rules.toUtf8(),model=names.model.toUtf8(),options=names.options.toUtf8();
    for(int n=0;n<std::min(32,int(layouts.size()));++n){
        const auto layout=layouts[n].toUtf8(),variant=variants.value(n).toUtf8();
        const XkbNames config{rules.constData(),model.constData(),layout.constData(),variant.constData(),options.constData()};
        auto* map=compile(context,&config,0);if(!map)continue;
        GamepadKeyboardLayouts::Layout out;out.name=layouts[n].toUpper();if(!variants.value(n).isEmpty())out.name+=" ("+variants[n]+")";
        QVector<QString>* levels[]={&out.normal,&out.shift,&out.altGr,&out.shiftAltGr};
        for(unsigned level=0;level<4;++level)for(const auto scan:scans){
            const uint32_t* syms=nullptr;const int count=symbols(map,scan+8,0,level,&syms);QString value;
            for(int i=0;i<std::min(count,8);++i){char text[32]{};const int length=utf8(syms[i],text,sizeof(text));if(length>1)value+=QString::fromUtf8(text,length-1);
                else if(syms[i]>=0xfe50&&syms[i]<=0xfe5c){
                    static const QString accents=QString::fromUtf8("`´^~¯˘˙¨˚˝ˇ¸˛");value+=accents[int(syms[i]-0xfe50)];
                }}
            if(value.isEmpty()||!value.front().isPrint())value.clear();
            levels[level]->push_back(value);
        }
        release(map);result.push_back(out);
    }
    destroy(context);return result;
}
#endif
}
GamepadKeyboardLayouts::Layout GamepadKeyboardLayouts::fallback(){
    Layout out;out.name="US";
    const QString normal=QStringLiteral("`1234567890-=qwertyuiop[]\\asdfghjkl;'zxcvbnm,./\\");
    const QString shift=QStringLiteral("~!@#$%^&*()_+QWERTYUIOP{}|ASDFGHJKL:\"ZXCVBNM<>?|");
    for(const auto c:normal)out.normal.push_back(QString(c));
    for(const auto c:shift)out.shift.push_back(QString(c));
    out.altGr=out.normal;out.shiftAltGr=out.shift;return out;
}
struct GamepadKeyboardLayouts::Job {std::atomic_bool done{false};QVector<Layout> layouts;};
GamepadKeyboardLayouts::GamepadKeyboardLayouts(QObject* parent):QObject(parent),layouts_{fallback()}{
    poll_.setInterval(40);connect(&poll_,&QTimer::timeout,this,[this]{if(!job_||!job_->done)return;
        worker_->wait();delete worker_;worker_=nullptr;
        auto incoming=std::move(job_->layouts);job_.reset();poll_.stop();
        if(incoming.isEmpty())incoming.push_back(fallback());
        layouts_=std::move(incoming);emit changed();
    });
}
GamepadKeyboardLayouts::~GamepadKeyboardLayouts(){if(worker_){worker_->wait();delete worker_;}}
void GamepadKeyboardLayouts::refresh(){
    if(job_)return;
    quintptr preferred=0;
#ifdef Q_OS_WIN
    preferred=quintptr(GetKeyboardLayout(0));
#endif
    job_=std::make_shared<Job>();auto job=job_;
    worker_=QThread::create([job,preferred]{job->layouts=discoverLayouts(preferred);job->done=true;});
    worker_->start();poll_.start();
}
