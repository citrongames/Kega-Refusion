#pragma once
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QSet>

// Files below the configured media root keep portable relative identities.
// External locations are kept separately for each desktop OS, like DataFolders.
namespace PackSettings {
inline QString pathKey(const QString& path){
    auto key=QDir::cleanPath(QDir::fromNativeSeparators(QFileInfo(path).absoluteFilePath()));
#ifdef Q_OS_WIN
    key=key.toCaseFolded();
#endif
    return key;
}
inline QString externalKey(){
#ifdef Q_OS_WIN
    return QStringLiteral("packs/disabledWindows");
#else
    return QStringLiteral("packs/disabledLinux");
#endif
}
inline QStringList disabled(QSettings& settings,const QString& mediaRoot){
    QStringList paths;
    for(const auto& path:settings.value("packs/disabledRelative").toStringList())
        if(!QDir::isAbsolutePath(path)&&path!=".."&&!path.startsWith("../"))paths<<pathKey(QDir(mediaRoot).filePath(path));
    for(const auto& path:settings.value(externalKey()).toStringList())if(QDir::isAbsolutePath(path))paths<<pathKey(path);
    paths.removeDuplicates();return paths;
}
inline void setEnabled(QSettings& settings,const QString& mediaRoot,const QStringList& paths,bool enabled){
    auto relative=settings.value("packs/disabledRelative").toStringList();
    auto external=settings.value(externalKey()).toStringList();
    for(const auto& path:paths){
        const auto key=pathKey(path);const auto rel=QDir(pathKey(mediaRoot)).relativeFilePath(key);
        const bool inside=rel!=".."&&!rel.startsWith("../")&&!QDir::isAbsolutePath(rel);
        auto& list=inside?relative:external;const auto value=inside?rel:key;
        list.removeAll(value);if(!enabled)list<<value;
    }
    settings.setValue("packs/disabledRelative",relative);settings.setValue(externalKey(),external);
}
inline QString picoKey(bool zones){return zones?QStringLiteral("packs/picoZonesEnabled"):QStringLiteral("packs/picoPagesEnabled");}
}
