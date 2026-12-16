#include "MegaDriveBios.h"
#include "DataFolders.h"
#include "i18n/Localization.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSettings>

namespace MegaDriveBios {
namespace {
constexpr int romSize = 2048;
constexpr auto selectionKey = "bios/megaDrive";
QByteArray readRom(const QFileInfo& info) {
    // The 16 KiB dump distributed under the GX filename has zero padding.
    if (!info.isFile() || (info.size() != romSize && info.size() != 16384)) return {};
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly)) return {};
    auto bytes = file.read(16385);
    if (bytes.size() == 16384 && bytes.sliced(romSize) == QByteArray(16384-romSize, 0))
        bytes.truncate(romSize);
    if (bytes.size() != romSize || QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() != sha256)
        return {};
    return bytes;
}
}

QStringList images(const QString& directory) {
    if (directory.isEmpty()) return {};
    QStringList names;
    const auto files = QDir(directory).entryInfoList(QDir::Files | QDir::Readable, QDir::Name);
    for (const auto& file : files)
        if (!readRom(file).isEmpty()) names.append(file.fileName());
    return names;
}

QString selection(const QString& dataPath) {
    QSettings settings(QDir(dataPath).filePath("settings.ini"), QSettings::IniFormat);
    return settings.value(QLatin1String(selectionKey)).toString();
}

bool select(const QString& dataPath, const QString& selected, QString& error) {
    error.clear();
    if (!selected.isEmpty() && selected != disabled &&
        find(DataFolders::path(dataPath, QStringLiteral("bios")), selected).bytes.isEmpty()) {
        error = Localization::text(QStringLiteral("Недоступен: %1")).arg(selected);
        return false;
    }
    QSettings settings(QDir(dataPath).filePath("settings.ini"), QSettings::IniFormat);
    if (selected.isEmpty()) settings.remove(QLatin1String(selectionKey));
    else settings.setValue(QLatin1String(selectionKey), selected);
    settings.sync();
    if (settings.status() == QSettings::NoError) return true;
    error = Localization::text(QStringLiteral("Не удалось сохранить выбор BIOS."));
    return false;
}

Image find(const QString& directory, const QString& selected) {
    if (directory.isEmpty() || selected == disabled) return {};
    const QDir folder(directory);
    if (!selected.isEmpty()) {
        if (selected.contains('/') || selected.contains('\\') || selected.contains(':')) return {};
        const QFileInfo file(folder.filePath(selected));
        if (auto bytes = readRom(file); !bytes.isEmpty()) return {file.absoluteFilePath(), bytes};
        return {};
    }
    const QFileInfo canonical(folder.filePath(QLatin1String(fileName)));
    if (auto bytes = readRom(canonical); !bytes.isEmpty()) return {canonical.absoluteFilePath(), bytes};
    const auto files = folder.entryInfoList(QDir::Files | QDir::Readable, QDir::NoSort);
    for (const auto& file : files) {
        if (file.fileName() == canonical.fileName()) continue;
        if (auto bytes = readRom(file); !bytes.isEmpty()) return {file.absoluteFilePath(), bytes};
    }
    return {};
}

QStringList importDirectory(const QString& source, const QString& dataPath, QString& error) {
    error.clear();
    const auto image = find(source);
    if (image.bytes.isEmpty()) {
        error = Localization::text(QStringLiteral("В папке не найден BIOS Mega Drive (Genesis OS)."));
        return {};
    }
    const QDir folder(DataFolders::path(dataPath, QStringLiteral("bios")));
    if (!find(folder.absolutePath()).bytes.isEmpty()) return {};
    if (!QDir().mkpath(folder.absolutePath())) {
        error = Localization::text(QStringLiteral("Не удалось создать каталог BIOS: %1")).arg(folder.absolutePath());
        return {};
    }
    QFile file(folder.filePath(QLatin1String(fileName)));
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        error = Localization::text(QStringLiteral("Не удалось создать BIOS %1: %2")).arg(file.fileName(), file.errorString());
        return {};
    }
    if (file.write(image.bytes) != image.bytes.size() || !file.flush()) {
        error = Localization::text(QStringLiteral("Не удалось записать BIOS %1: %2")).arg(file.fileName(), file.errorString());
        file.close();
        file.remove();
        return {};
    }
    return {QStringLiteral("Mega Drive (Genesis OS)")};
}
}
