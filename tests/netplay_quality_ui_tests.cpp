#include "ui/NetplayLobby.h"
#include "ui/GamepadMenu.h"
#include "ui/GamepadLibrary.h"
#include <QMenu>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QDialog>
#include <QLineEdit>
#include <QTimer>
#include <QClipboard>
#include <QElapsedTimer>
#include <QVariantAnimation>
#include <QKeyEvent>
#include "i18n/Localization.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QJsonArray>
#include <QLabel>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>
#include <cstdio>
#include <stdexcept>

namespace {
void require(bool value,const char* message) {if(!value)throw std::runtime_error(message);}
QString text(const char* source) {return Localization::text(QString::fromUtf8(source));}
QJsonObject sample(int ping=42,int delay=3) {
    return {{"active",true},{"pingMs",ping},{"jitterMs",7},{"delayFrames",delay},
        {"rollbackFrames",12},{"rollbackEvents",2},{"maxRollbackFrames",8},
        {"peers",QJsonArray{QJsonObject{{"id","7"},{"pingMs",40},{"jitterMs",6}},
            QJsonObject{{"id","9"},{"pingMs",-1},{"jitterMs",0}}}}};
}
void checkLobby(const QString& language,const QString& projectRoot) {
    QTemporaryDir data;require(data.isValid(),"language settings unavailable");
    {QSettings settings(data.filePath("settings.ini"),QSettings::IniFormat);settings.setValue("ui/language",language);settings.sync();}
    Localization::initialize(projectRoot,data.path());
    require(Localization::currentLanguage()==language,"requested UI language unavailable");
    NetplayLobby lobby;
    const QJsonArray participants{
        QJsonObject{{"id","0"},{"nickname","Local"},{"role","player1"},{"local",true},{"host",true},{"readiness","ready"},{"pingMs",0}},
        QJsonObject{{"id","7"},{"nickname","Peer"},{"role","player2"},{"readiness","ready"},{"pingMs",88}},
        QJsonObject{{"id","9"},{"nickname","Watcher"},{"role","spectator"},{"readiness","ready"},{"pingMs",55}}};
    QJsonObject state{{"active",true},{"host",true},{"participants",participants}};
    lobby.setLobbyState(state);lobby.show();QApplication::processEvents();
    auto* summary=lobby.findChild<QLabel*>(QStringLiteral("netplayQuality"));
    auto* table=lobby.findChild<QTableWidget*>(QStringLiteral("netplayParticipants"));
    require(summary&&table,"quality summary or participant table missing");
    require(summary->text()==text("Качество связи появится после запуска игры"),"pre-game quality did not show an honest placeholder");
    require(table->item(1,3)->text()==text("%1 мс").arg(88)&&table->item(1,3)->toolTip().contains("TCP"),"pre-game ping is not marked as TCP");
    require(table->item(0,3)->text()==QStringLiteral("—"),"local row displayed a fake zero network ping");
    auto* role=qobject_cast<QComboBox*>(table->cellWidget(1,1));
    require(role,"host role control missing");table->selectRow(1);int roleRequests=0;
    QObject::connect(&lobby,&NetplayLobby::roleRequested,&lobby,[&](const QString&,const QString&){++roleRequests;});
    lobby.setNetworkQuality(sample());QApplication::processEvents();
    const QString expected=text("У вас: пинг %1 · разброс %2\nВвод: %3 кадр. (авто) · Откаты: %4 кадр./с")
        .arg(text("%1 мс").arg(42),text("%1 мс").arg(7),QStringLiteral("3"),QStringLiteral("12"));
    require(summary->text()==expected,"local ping, jitter, auto delay or rollback rate label incorrect");
    require(summary->toolTip().contains(language=="ru"?QStringLiteral("а не частота кадров игры"):QStringLiteral("not game FPS")),"rollback rate tooltip does not distinguish resimulation from game FPS");
    require(summary->toolTip().contains("2")&&summary->toolTip().contains("8"),"rollback events or maximum length missing from tooltip");
    require(table->item(1,3)->text()==text("%1 мс").arg(40)&&table->item(1,3)->toolTip().contains("UDP"),"gameplay UDP ping did not replace lobby TCP ping");
    require(table->item(2,3)->text()==text("%1 мс").arg(55)&&table->item(2,3)->toolTip()==text("Служебный пинг лобби (TCP). Измерение игрового пинга сейчас недоступно."),"unmeasured peer lost the TCP fallback or promised unavailable gameplay stats");
    for(int i=0;i<5;++i)lobby.setNetworkQuality(sample());
    require(table->cellWidget(1,1)==role&&table->currentRow()==1&&roleRequests==0,"quality updates rebuilt role controls, changed selection or emitted a role request");
    auto unknown=sample(-1,-1);unknown.insert("rollbackFrames",0);unknown.insert("peers",QJsonArray{});
    lobby.setNetworkQuality(unknown);
    require(summary->text()==text("У вас: пинг %1 · разброс %2\nВвод: %3 кадр. (авто) · Откаты: %4 кадр./с")
        .arg(QStringLiteral("—"),QStringLiteral("—"),QStringLiteral("—"),QStringLiteral("0")),"unknown ping or spectator input delay displayed a fake zero");
    const QString beforeHidden=summary->text();lobby.hide();lobby.setNetworkQuality(sample(99,4));
    require(summary->text()==beforeHidden,"hidden lobby updated widgets instead of caching the sample");
    auto renamedRoster = participants;
    auto renamedPeer = renamedRoster.at(1).toObject();
    renamedPeer.insert("nickname", "Renamed peer");
    renamedRoster.replace(1, renamedPeer);
    state.insert("participants", renamedRoster);
    lobby.setLobbyState(state);
    require(table->item(1,0)->text()==QStringLiteral("Peer"),"hidden lobby rendered a roster update");
    lobby.show();QApplication::processEvents();
    require(table->item(1,0)->text()==QStringLiteral("Renamed peer"),"reopened lobby lost latest roster");
    require(summary->text().contains("99")&&summary->text().contains("4")&&table->cellWidget(1,1)==role&&table->currentRow()==1,"opening lobby did not apply latest cached sample without rebuilding roles");
    lobby.setNetworkQuality({{"active",false}});
    require(summary->text()==text("Качество связи появится после запуска игры")&&table->item(1,3)->text()==text("%1 мс").arg(88),"inactive quality retained stale game measurements");
    auto* cable=lobby.findChild<QCheckBox*>(QStringLiteral("netplayLinkCable"));
    require(cable&&cable->text().contains(QStringLiteral("Gear-to-Gear"))&&cable->isEnabled(),
        "host cable switch does not expose Game Gear support");
    QObject::connect(&lobby, &NetplayLobby::linkCableRequested, &lobby, [&] { lobby.setLobbyState(state); });
    cable->click();
    require(!cable->isChecked(), "unchanged authoritative state did not undo a rejected action");
    state.insert("linkCable",true);state.insert("playerCount",8);lobby.setLobbyState(state);
    auto* cableRole=qobject_cast<QComboBox*>(table->cellWidget(1,1));
    require(cableRole&&cableRole->count()==3&&
        cableRole->itemText(1)==text("Игрок %1 · консоль %2").arg(1).arg(QStringLiteral("A"))&&
        cableRole->itemText(2)==text("Игрок %1 · консоль %2").arg(2).arg(QStringLiteral("B"))&&
        cableRole->itemData(0)==QStringLiteral("spectator")&&roleRequests==0,
        "cable roles do not identify two separate consoles and spectator without emitting requests");
    state.insert("host",false);lobby.setLobbyState(state);
    require(!cable->isEnabled()&&!table->cellWidget(1,1)&&
        table->item(1,1)->text()==text("Игрок %1 · консоль %2").arg(2).arg(QStringLiteral("B"))&&
        table->item(2,1)->text()==text("Зритель"),
        "client cable roles or host-only switching incorrect");
    state.insert("linkCable",false);state.insert("playerCount",2);lobby.setLobbyState(state);
    require(table->item(1,1)->text()==text("Игрок %1").arg(2)&&roleRequests==0,
        "disabling cable did not restore ordinary role names");
    state.insert("active",false);lobby.setLobbyState(state);
    require(summary->isHidden(),"quality summary stayed visible after leaving session");
}

void checkGamepad(const QString& language,const QString& projectRoot) {
    QTemporaryDir data;require(data.isValid(),"gamepad settings unavailable");
    {QSettings settings(data.filePath("settings.ini"),QSettings::IniFormat);settings.setValue("ui/language",language);settings.sync();}
    Localization::initialize(projectRoot,data.path());
    QWidget window;window.resize(1280,800);
    QSettings uiSettings(data.filePath("settings.ini"),QSettings::IniFormat);
    GamepadMenu menu(&window);menu.configureLibrary(uiSettings,data.path());menu.resize(window.size());window.show();menu.show();
    QObject::connect(&menu,&GamepadMenu::activated,&menu,[](QAction* a){a->trigger();});
    NetplayLobby lobby(&window);lobby.setGamepadMenu(&menu);
    QJsonArray peers{
        QJsonObject{{"id","0"},{"nickname","Host"},{"role","player1"},{"local",true},{"host",true},{"readiness","ready"}},
        QJsonObject{{"id","7"},{"nickname","Guest"},{"role","spectator"},{"readiness","rom-missing"},{"pingMs",50}}};
    QJsonObject state{{"active",true},{"host",true},{"status","Connected"},{"participants",peers},{"playerCount",8},
        {"invite","kega://127.0.0.1:1234?key=secret"},{"inviteWithPassword","secret-password"},{"lanInvite","lan-secret"},
        {"allowCommands",true},{"allowDownloads",true},
        {"rom",QJsonObject{{"filename","Fixture.md"},{"status","missing"},{"canSelect",true},{"canDownload",false},{"canCancel",false}}}};
    auto action=[&](const char* name){auto* a=menu.findChild<QAction*>(name);require(a,"gamepad lobby action missing");return a;};
    auto page=[&](const char* name){auto* p=menu.findChild<QMenu*>(name);require(p,"gamepad lobby page missing");return p;};
    lobby.setLobbyState(state);lobby.present();
    require(!lobby.isVisible()&&menu.activePage()==page("gamepadNetplayLobby"),"gamepad lobby opened a desktop window");
    auto capture=[&](const QString& name){const auto output=qEnvironmentVariable("KEGA_NETWORK_PREVIEW_DIR");if(output.isEmpty())return;
        for(auto* animation:menu.findChildren<QVariantAnimation*>())animation->setCurrentTime(animation->duration());
        QDir().mkpath(output);require(menu.grab().save(QDir(output).filePath(language+"-"+name+".png")),"network UI screenshot failed");};
    capture("lobby");menu.openPage(page("gamepadNetplayParticipants"));capture("participants");

    auto* participant=page("gamepadNetplayPeer7");
    require(participant->menuAction()->property("gamepadSubtitle").toString().contains(text("Зритель"))&&
            participant->menuAction()->property("gamepadSubtitle").toString().contains(text("Нет ROM")),"role/readiness absent from participant list");
    QString chosenId,chosenRole;int roles=0;
    QObject::connect(&lobby,&NetplayLobby::roleRequested,&lobby,[&](const QString& id,const QString& role){chosenId=id;chosenRole=role;++roles;});
    menu.openPage(page("gamepadNetplayParticipants"));menu.openPage(participant);menu.openPage(page("gamepadNetplayRoles7"));
    require(menu.activePage()->actions().size()==9,"multitap roles missing");
    menu.activePage()->actions()[8]->trigger();require(chosenId=="7"&&chosenRole=="player8"&&roles==1,"role action did not reach existing lobby");
    state.insert("linkCable",true);lobby.setLobbyState(state);menu.openPage(page("gamepadNetplayRoles7"));
    require(menu.activePage()->actions().size()==3&&menu.activePage()->actions()[2]->text().contains("B"),"link cable topology not refreshed");
    auto* stable=menu.activePage()->actions()[1];menu.navigate(MenuNavigation::Down);auto* selected=menu.selectedAction();
    const int objects=menu.findChildren<QObject*>().size();QElapsedTimer elapsed;elapsed.start();
    for(int i=0;i<1000;++i)lobby.setNetworkQuality(sample(10+i%7,3));
    require(menu.activePage()->actions()[1]==stable&&menu.selectedAction()==selected&&roles==1,"quality update rebuilt roles or lost focus");
    require(menu.findChildren<QObject*>().size()==objects,"network updates accumulated UI objects");
    std::printf("%s: 1000 visible lobby quality updates: %.2f ms; object count stable\n",qPrintable(language),elapsed.nsecsElapsed()/1000000.0);
    action("netplayCopyInvite")->trigger();require(QApplication::clipboard()->text()==state["invite"].toString(),"copy invitation");
    action("netplayCopyWithPassword")->trigger();require(QApplication::clipboard()->text()=="secret-password","copy password invitation");
    for(auto* a:menu.findChildren<QAction*>())require(!a->text().contains("secret")&&!a->toolTip().contains("secret"),"invitation leaked in gamepad labels");
    int permissions=0;QObject::connect(&lobby,&NetplayLobby::allowCommandsRequested,&lobby,[&](bool enabled){require(!enabled,"permission toggle direction");++permissions;state.insert("allowCommands",enabled);lobby.setLobbyState(state);});
    action("netplayAllowCommands")->trigger();require(permissions==1&&!action("netplayAllowCommands")->isChecked(),"host permissions did not update");
    int kicks=0,bans=0;QObject::connect(&lobby,&NetplayLobby::kickRequested,&lobby,[&](const QString& id){require(id=="7","kick wrong peer");++kicks;});
    QObject::connect(&lobby,&NetplayLobby::banRequested,&lobby,[&](const QString& id,bool permanent){require(id=="7","ban wrong peer");bans+=permanent?2:1;});
    participant->findChild<QAction*>("netplayKick")->trigger();participant->findChild<QAction*>("netplaySessionBan")->trigger();participant->findChild<QAction*>("netplayPermanentBan")->trigger();
    require(kicks==1&&bans==3,"moderation not routed");
    int stop=0;QObject::connect(&lobby,&NetplayLobby::stopWaitingRequested,&lobby,[&]{++stop;});
    state.insert("connectionWaiting",true);lobby.setLobbyState(state);action("netplayStopWaiting")->trigger();require(stop==1,"stop waiting unavailable");
    state.insert("host",false);state.insert("connectionWaiting",false);
    state.insert("rom",QJsonObject{{"filename","Fixture.md"},{"status","missing"},{"canSelect",true},{"canDownload",true}});lobby.setLobbyState(state);
    require(!page("gamepadNetplayRoles7")->isEnabled()&&!action("netplayAllowCommands")->isEnabled()&&!action("netplayLinkCable")->isEnabled(),"client obtained host controls");
    participant->findChild<QAction*>("netplayKick")->trigger();require(kicks==1,"disabled peer menu permitted client moderation");
    int downloads=0,cancels=0;QObject::connect(&lobby,&NetplayLobby::downloadRomRequested,&lobby,[&]{++downloads;});
    QObject::connect(&lobby,&NetplayLobby::cancelTransferRequested,&lobby,[&]{++cancels;});
    action("netplayDownloadRom")->trigger();require(downloads==1,"download request missing");
    state.insert("rom",QJsonObject{{"filename","Fixture.md"},{"status","downloading"},{"progress",37},{"canCancel",true}});lobby.setLobbyState(state);
    action("netplayCancelTransfer")->trigger();require(cancels==1,"cancel transfer missing");
    state.insert("rom",QJsonObject{{"filename","Fixture.md"},{"status","missing"},{"canSelect",true}});lobby.setLobbyState(state);
    QString selectedRom;QObject::connect(&lobby,&NetplayLobby::selectRomRequested,&lobby,[&](const QString& value){selectedRom=value;});
    QTimer::singleShot(0,&menu,[&]{require(menu.filePicker()->isVisible(),"ROM selection not in gamepad UI");emit menu.filePicker()->fileSelected(data.filePath("Fixture.md"));});
    action("netplaySelectRom")->trigger();require(selectedRom==data.filePath("Fixture.md"),"ROM selection lost");
    menu.openPage(participant);peers.removeAt(1);state.insert("participants",peers);lobby.setLobbyState(state);
    require(menu.activePage()!=participant,"departed peer kept dangling page");QApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    require(!menu.findChild<QMenu*>("gamepadNetplayPeer7"),"departed peer menu leaked");
    lobby.dismiss();require(!menu.activePage(),"leaving retained lobby subpages");
    const auto old=action("gamepadNetplayStatus")->text();state.insert("status","Hidden update");lobby.setLobbyState(state);
    require(action("gamepadNetplayStatus")->text()==old,"hidden couch lobby rendered updates");lobby.present();require(action("gamepadNetplayStatus")->text()=="Hidden update","reopened lobby stale");
    lobby.dismiss();state.insert("active",false);lobby.setLobbyState(state);
    // Real existing dialogs own validation and values; only their rendering changes.
    int created=0,joined=0;
    auto submit=[&](const char* title){auto* form=menu.activePage();require(form,"setup page missing");
        for(auto* a:form->actions())if(a->text()==text(title)){a->trigger();return;}
        throw std::runtime_error("setup submit action missing");};

    QObject::connect(&lobby,&NetplayLobby::createRequested,&lobby,[&](quint16 port,const QString& address,const QString& password,const QString&){require(port==33445&&address=="127.0.0.1"&&password=="hidden-password","create values lost");++created;state.insert("active",true);state.insert("host",true);lobby.setLobbyState(state);});
    QTimer::singleShot(0,&menu,[&]{
        auto* line=lobby.findChild<QLineEdit*>("netplayAdvertisedAddress");require(line,"create fields missing");auto* dialog=qobject_cast<QDialog*>(line->window());require(dialog&&!dialog->isVisible(),"native create dialog shown");
        auto* password=lobby.findChild<QLineEdit*>("netplayCreatePassword");require(password->echoMode()==QLineEdit::Password,"password unmasked");password->setText("hidden-password");
        auto* ok=dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);line->setText("https://invalid:33445");submit("Создать");require(!created&&!dialog->findChild<QLabel*>("netplaySetupError")->text().isEmpty(),"address validation bypassed");
        capture("create-error");line->setText("127.0.0.1");submit("Создать");
    });
    lobby.showCreateDialog();require(created==1&&menu.activePage()==page("gamepadNetplayLobby"),"create did not return to gamepad lobby");
    QApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);lobby.dismiss();state.insert("active",false);lobby.setLobbyState(state);
    QObject::connect(&lobby,&NetplayLobby::joinRequested,&lobby,[&](const QString& invite,const QString& password){require(invite=="private-invite"&&password=="private-password","join values lost");if(!joined++){lobby.showError("Connection failed");return;}state.insert("active",true);state.insert("host",false);lobby.setLobbyState(state);});
    QTimer::singleShot(0,&menu,[&]{
        auto* invite=lobby.findChild<QLineEdit*>("netplayJoinInvite");require(invite&&invite->echoMode()==QLineEdit::Password,"invite unmasked");auto* dialog=qobject_cast<QDialog*>(invite->window());require(dialog&&!dialog->isVisible(),"native join dialog shown");
        submit("Присоединиться");require(!joined,"empty invitation submitted");

        QTimer::singleShot(0,&menu,[&]{
            require(menu.filePicker()&&menu.filePicker()->isVisible(),"manual invite keyboard not shown");
            for(const auto ch:QStringLiteral("private-invite")){QKeyEvent key(QEvent::KeyPress,Qt::Key_unknown,Qt::NoModifier,QString(ch));menu.filePicker()->handleKey(&key);}
            capture("manual-invite");QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);menu.filePicker()->handleKey(&enter);
        });
        menu.activePage()->findChild<QAction*>("netplayJoinInvite")->trigger();require(invite->text()=="private-invite","manual invitation entry failed");
        QApplication::clipboard()->setText("private-invite");auto* paste=menu.activePage()->findChild<QAction*>("netplayPasteInvite");require(paste,"paste action missing");paste->trigger();
        require(invite->text()=="private-invite","clipboard paste failed");auto* password=lobby.findChild<QLineEdit*>("netplayJoinPassword");password->setText("private-password");submit("Присоединиться");
        require(joined==1&&dialog->findChild<QLabel*>("netplaySetupError")->text()=="Connection failed","connection error not inline");capture("join");
        for(auto* a:menu.activePage()->findChildren<QAction*>())require(!a->text().contains("private-"),"setup secret exposed");submit("Присоединиться");
    });
    lobby.showJoinDialog();require(joined==2&&menu.activePage()==page("gamepadNetplayLobby"),"join did not return to gamepad lobby");
    lobby.dismiss();QApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    require(lobby.findChildren<QDialog*>().isEmpty(),"setup dialog leaked");
    // Cancellation must not create/join a session, and must release its form.
    state.insert("active",false);lobby.setLobbyState(state);QTimer::singleShot(0,&menu,[&]{menu.navigate(MenuNavigation::Back);});lobby.showJoinDialog();
    require(joined==2&&!menu.activePage(),"cancel created a connection or retained a form");
    menu.hide();lobby.present();require(lobby.isVisible(),"desktop fallback lost");lobby.dismiss();
}
}
int main(int argc,char** argv) {
    QApplication app(argc,argv);
    try {
        const QString root=app.arguments().size()>1?app.arguments()[1]:QDir::currentPath();
        checkLobby(QStringLiteral("ru"),root);checkLobby(QStringLiteral("en"),root);
        checkGamepad(QStringLiteral("ru"),root);checkGamepad(QStringLiteral("en"),root);
        std::puts("lobby local quality: RU/EN, UDP/TCP fallback, unknown values, stable roles/selection, cable roles, hidden cache and inactive cleanup passed");return 0;
    } catch(const std::exception& error) {std::fprintf(stderr,"quality UI test failed: %s\n",error.what());return 1;}
}
