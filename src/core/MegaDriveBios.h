#pragma once
#include <QByteArray>
#include <QStringList>

namespace MegaDriveBios {
inline constexpr char fileName[] = "bios_MD.bin";
inline constexpr char sha256[] = "5a5497f47bf3892d60476151494b8e5b7949e6db728ed513d162095d54de1b9a";
struct Image {
    QString path;
    QByteArray bytes;
};
// An empty selection means automatic. This sentinel cannot be a basename.
inline const QString disabled = QStringLiteral(":/none");
QStringList images(const QString& directory);
QString selection(const QString& dataPath);
bool select(const QString& dataPath, const QString& selected, QString& error);
Image find(const QString& directory, const QString& selected = {});
QStringList importDirectory(const QString& source, const QString& dataPath, QString& error);
}
