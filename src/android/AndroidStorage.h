#pragma once
#include <QString>
class QSettings;
namespace AndroidStorage {
void trimCache(bool small);
void initialize(QSettings& settings);
QString mount(QSettings& settings,const QString& uri,const QString& name,bool tree);
}
