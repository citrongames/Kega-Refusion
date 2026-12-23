#pragma once
#include <QWidget>
#include <QStringList>
#include <atomic>
#include <memory>
class GameLibrary;
class GamepadMenu;
class QMenu;
class QSettings;
class QTreeWidget;
class QLabel;
class QPushButton;
class PacksSettingsPage final : public QWidget {
    Q_OBJECT
public:
    PacksSettingsPage(GameLibrary& catalog,QSettings& settings,QString mediaRoot,QString pagesRoot,QString zonesRoot,QWidget* parent=nullptr);
    ~PacksSettingsPage() override;
    void refresh(bool force=false);
    void bindGamepad(QMenu& menu,GamepadMenu& ui);
    void setFolder(const QString& category,const QString& path);
signals:
    void folderRequested(const QString& category,const QString& path);
    void contentsChanged();
    void picoPacksChanged();
private:
    GameLibrary& catalog_;
    QSettings& settings_;
    QString mediaRoot_,pagesRoot_,zonesRoot_;
    QTreeWidget* list_;
    QLabel* path_;
    QPushButton* add_;
    QPushButton* check_;
    QPushButton* remove_;
    QPushButton* open_;
    int pageCount_=-1,zoneCount_=-1;
    bool picoLoading_=false;
    std::shared_ptr<std::atomic_bool> cancel_;
    void rebuild();
    void selectionChanged();
};
