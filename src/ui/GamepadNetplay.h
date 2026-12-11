#pragma once
#include <QObject>
#include <QPointer>
#include <QHash>
#include <functional>
class GamepadMenu;
class NetplayLobby;
class QMenu;
class QAction;
class QAbstractButton;
class QLabel;
// Projection of the existing lobby widgets/actions; no network state or transport.
class GamepadNetplay final : public QObject {
public:
    GamepadNetplay(NetplayLobby&, GamepadMenu&);
    ~GamepadNetplay() override;
    void show();
    void close();
    void refresh();
    bool active() const;
private:
    NetplayLobby& lobby_;
    QPointer<GamepadMenu> ui_;
    QPointer<QMenu> root_;
    QMenu *participants_=nullptr, *quality_=nullptr;
    QAction *status_=nullptr, *romName_=nullptr, *romStatus_=nullptr, *progress_=nullptr;
    QAction *address_=nullptr, *qualityText_=nullptr, *qualityFrames_=nullptr;
    bool opened_=false;
    QVector<std::function<void()>> updates_;
    struct Peer { QMenu *page=nullptr,*roles=nullptr; QAction *status=nullptr; QVector<QAction*> moderation; };
    QHash<QString,Peer> peers_;
    QAction* button(QMenu*, QAbstractButton*);
    QAction* information(QMenu*, const QString& name={});
    int row(const QString&) const;
    void refreshPeers();
    void refreshRoles(const QString&);
};
