#pragma once
#include <QString>
#include <QRectF>
#include <QVector>
#include <array>
#include <functional>
namespace PicoBook {
struct Zone { QRectF bounds; quint32 id=0; };
struct Page { QRectF bounds{60,760,353,251}; unsigned hardware=0; QString image; QVector<Zone> zones; };
struct Book { std::array<Page,7> pages; int lastPage=6; QString title,error,coverage; bool zones=false,images=false; };
Book load(const QString& zoneRoot,const QString& imageRoot,const QByteArray& sha256, const std::function<bool()>& canceled = {}, bool useZones=true, bool useImages=true);
}
