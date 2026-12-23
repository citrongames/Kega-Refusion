#undef NDEBUG
#include "i18n/Localization.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>
#include <cassert>

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir root;
    assert(root.isValid());
    const QString appPath = QDir(root.path()).filePath(QStringLiteral("app"));
    const QString dataPath = QDir(root.path()).filePath(QStringLiteral("data"));
    assert(QDir().mkpath(appPath));
    assert(QDir().mkpath(QDir(dataPath).filePath(QStringLiteral("languages"))));
    QSettings settings(QDir(dataPath).filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("ui/language"), QStringLiteral("unavailable"));
    settings.sync();
    Localization::initialize(appPath, dataPath);
    assert(Localization::currentLanguage() == QLatin1String("en"));
    assert(Localization::text(QStringLiteral("Достижения выключены")) ==
           QLatin1String("Achievements disabled"));

    assert(Localization::text(QStringLiteral("Настройки…")) == QStringLiteral("Settings…"));

    QJsonObject partial;
    partial.insert(QStringLiteral("code"), QStringLiteral("xx"));
    partial.insert(QStringLiteral("name"), QStringLiteral("Test language"));
    partial.insert(QStringLiteral("translations"),
        QJsonObject{{QStringLiteral("Пауза"), QStringLiteral("Custom pause")}});
    QFile catalog(QDir(dataPath).filePath(QStringLiteral("languages/xx.json")));
    assert(catalog.open(QIODevice::WriteOnly));
    assert(catalog.write(QJsonDocument(partial).toJson()) > 0);
    catalog.close();
    settings.setValue(QStringLiteral("ui/language"), QStringLiteral("xx"));
    settings.sync();
    Localization::initialize(appPath, dataPath);
    assert(Localization::currentLanguage() == QLatin1String("xx"));
    assert(Localization::text(QStringLiteral("Пауза")) == QLatin1String("Custom pause"));
    assert(Localization::text(QStringLiteral("Достижения выключены")) ==
           QLatin1String("Achievements disabled"));
    if(argc>1){
        const QString source=QString::fromLocal8Bit(argv[1]);
        QFile en(QDir(source).filePath("languages/en.json")),ru(QDir(source).filePath("languages/ru.json"));
        assert(en.open(QIODevice::ReadOnly)&&ru.open(QIODevice::ReadOnly));
        const auto english=QJsonDocument::fromJson(en.readAll()).object()["translations"].toObject();
        const auto russian=QJsonDocument::fromJson(ru.readAll()).object()["translations"].toObject();
        for(auto it=english.begin();it!=english.end();++it)assert(russian.contains(it.key()));
        for(const auto* raw:{"Паки","Все паки в папке","Страницы Pico","Зоны Pico","Встроенные зоны",
                             "Добавить локальный пак…","Обложки и описания","Проверить","Папка по умолчанию",
                             "База распознавания DAT","Описания LaunchBox","Видимость кнопок","Неверный пароль."}){
            const auto key=QString::fromUtf8(raw);
            assert(!english.value(key).toString().isEmpty() && english.value(key).toString()!=key);
            assert(russian.value(key).toString()==key);
        }
        settings.setValue("ui/language","ru");settings.sync();Localization::initialize(source,dataPath);
        for(const auto& key:{QStringLiteral("Обложки и описания"),QStringLiteral("Запись ввода и видео"),QStringLiteral("Список"),QStringLiteral("Открыто: хардкор")})assert(Localization::text(key)==key);
    }
    return 0;
}
