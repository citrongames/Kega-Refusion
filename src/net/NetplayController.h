#pragma once
#include "NetTransport.h"
#include "NetFileTransfer.h"
#include "NetDatagramChannel.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <QThread>
#include <memory>
#include <vector>
class EmulationSession;
class QSettings;
class QWidget;
class NetplayLobby;
class GamepadMenu;
class NetTransferWorker;
class NetAddressDiscovery;
class NetplayController final : public QObject {
    friend class NetplayScenario;
    Q_OBJECT
public:
    NetplayController(EmulationSession&, const QString& dataPath, QSettings&, QWidget* parentWindow);
    ~NetplayController() override;
    void setGamepadMenu(GamepadMenu*);
    void createSession();
    void joinSession();
    void showLobby();
    void leaveSession();
    void finishTemporarySessions(); // Call after the emulation thread has stopped.
    void setControllerTopology(int adapter, unsigned playerCount);
    bool active() const { return active_; }
    QString nickname() const;
    QJsonArray bannedPeers() const;
    void setNickname(const QString&);
    void unban(const QString&);
signals:
    void activeChanged(bool);
    void openRomRequested(const QString& path, bool allowPatches);
    void notice(const QString&);
    void sessionEnded(const QString& message);
    void connectionWaitingChanged(bool waiting);
    void readinessWaitingChanged(bool waiting);
private:
    void startHost(quint16, const QString&, const QString&, const QString& connectionId = {});
    void resolveHostAddress();
    void setHostAddress(const QString& address);
    void startJoin(const QString&, const QString&);
    void refreshLobby();
    void receive(quint64,kega::net::MessageKind,const QByteArray&);
    void sendState(quint64 peer);
    void sendInput();
    void acceptCommand(quint64,const QByteArray&);
    void releasePeerCommands(quint64 peer);
    void onGameLoaded(const QString&);
    void queueSnapshot(quint64,const QByteArray&);
    void beginIncomingSnapshot(qsizetype size,quint64 epoch);
    void updateWaiting();
    bool participantReadinessWaiting() const;
    void stopWaiting();
    void updateRoster();
    void announceContent();
    void applyLinkCableConfiguration(bool enabled);
    void normalizeRoles();
    int activePlayerCount() const;
    void compareContent();
    void prepareSource(const QString&, int archiveIndex, const QByteArray& effectiveRom);
    bool reserveTemporarySession(QString* error);
    void queueTemporaryCleanup();    EmulationSession& session_;
    QString dataPath_;
    QSettings& settings_;
    NetplayLobby* lobby_ = nullptr;
    kega::net::NetTransport transport_;
    kega::net::NetDatagramChannel datagrams_;
    QSet<quint64> udpReadyPeers_;
    QByteArray rosterBytes_, lastLobbyBytes_;
    QJsonObject networkQuality_;
    QJsonArray roleKinds_;
    bool jcart_=false;
    int jcartBase_=0;
    NetAddressDiscovery* addressDiscovery_=nullptr;
    QByteArray invitationKey_;
    QString invitationPassword_,lanInvite_,addressStatus_,connectionId_;
    QJsonArray connections_;
    bool automaticAddress_=false,addressPending_=false,addressRetry_=false;
    QThread fileThread_;
    NetTransferWorker* files_ = nullptr;
    QTimer inputTimer_, reconnectTimer_, snapshotTimer_;
    bool active_ = false, hosting_ = false, stopping_ = false;
    bool connectionLost_=false, remoteConnectionWaiting_=false, connectionWaiting_=false;
    bool remoteReadinessWaiting_=false, readinessWaiting_=false;
    bool allowCommands_ = true, allowDownloads_ = false;
    bool linkCable_ = false;
    int controllerAdapter_ = 0, playerCount_ = 2;
    bool adjustingRoles_ = false;
    bool gameReady_ = false, remoteGameOpen_ = false;
    QString invite_, inviteWithPassword_, gamePath_, gameName_, status_;
    QString joinInvite_, joinPassword_;
    QByteArray identity_, manifest_, localManifest_;
    QHash<quint64,QList<QByteArray>> heldFrames_;
    QHash<quint64,qint64> disconnectedAt_;
    QHash<quint64,qint64> commandTimes_;
    QHash<int,QSet<quint64>> heldCommandOwners_;
    bool snapshotRequested_=false;
    QString storageId_, downloadedPath_, downloadRoot_, loadedGamePath_;
    std::vector<std::unique_ptr<NetFileTransfer::TemporaryArea>> temporaryAreas_;
    bool temporaryModeCleared_ = false;
    int sourceArchiveIndex_=-1;
    quint64 sourceRevision_=0;
    quint64 hostEpoch_ = 0;
    quint64 localId_ = 0;
    int localRole_ = 0, reconnectAttempts_ = 0;
    QHash<quint64,QJsonObject> participants_;
    QHash<quint64,QByteArray> inputs_;
    QSet<quint64> readyPeers_, filePending_;
    QHash<quint64,QByteArray> outgoingSnapshots_;
    QHash<quint64,qsizetype> outgoingOffsets_;
    QByteArray incomingSnapshot_;
    qsizetype incomingSize_ = 0, pendingIncomingSize_=0;
    quint64 incomingEpoch_=0, applyingEpoch_=0, pendingIncomingEpoch_=0;
    quint64 linkCableRevision_=0, applyingLinkCableRevision_=0;
    bool fileChunkExpected_=false;
    qint64 transferDone_ = 0, transferTotal_ = 0;
    bool downloading_ = false;
};
