#include "GamepadNetplay.h"
#include "GamepadMenu.h"
#include "NetplayLobby.h"
#include "i18n/Localization.h"
#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>
#include <QJsonArray>
namespace { QString t(const char* s){return Localization::text(QString::fromUtf8(s));} }
GamepadNetplay::GamepadNetplay(NetplayLobby& lobby,GamepadMenu& ui):QObject(&lobby),lobby_(lobby),ui_(&ui) {
    root_=new QMenu(t("Лобби"),&ui);root_->setObjectName("gamepadNetplayLobby");
    status_=information(root_,"gamepadNetplayStatus");
    participants_=root_->addMenu(t("Участники"));participants_->setObjectName("gamepadNetplayParticipants");
    participants_->setProperty("gamepadRichList",true);
    auto* rom=root_->addMenu(t("Игра и ROM"));rom->setObjectName("gamepadNetplayRom");
    romName_=information(rom);romStatus_=information(rom);progress_=information(rom);
    button(rom,lobby_.selectRom_);button(rom,lobby_.downloadRom_);button(rom,lobby_.cancelTransfer_);
    button(rom,lobby_.linkCable_);
    auto* invites=root_->addMenu(t("Приглашение"));invites->setObjectName("gamepadNetplayInvitation");
    // Never put the invitation secret/password into a QAction title or tooltip.
    address_=information(invites);button(invites,lobby_.copyInvite_);button(invites,lobby_.copyWithPassword_);
    button(invites,lobby_.copyLanInvite_);button(invites,lobby_.retryAddress_);
    auto* rights=root_->addMenu(t("Права участников"));
    button(rights,lobby_.allowCommands_);button(rights,lobby_.allowDownloads_);
    quality_=root_->addMenu(t("Качество связи"));qualityText_=information(quality_);qualityFrames_=information(quality_);
    button(root_,lobby_.stopWaiting_);
    auto* leave=root_->addMenu(t("Выйти из сеанса"));leave->setProperty("gamepadDefaultBack",true);
    leave->setProperty("gamepadHeading",t("Выйти из сеанса?"));button(leave,lobby_.leave_);
    updates_.push_back([this,leave,invites]{leave->setEnabled(lobby_.leave_->isEnabled());invites->setEnabled(lobby_.state_.value("host").toBool());});
    connect(&ui,&GamepadMenu::pageClosed,this,[this](QMenu* page){if(page==root_)opened_=false;});
    connect(&ui,&GamepadMenu::pageOpened,this,[this](QMenu* page){
        if(!active())return;
        for(auto it=peers_.cbegin();it!=peers_.cend();++it)if(it->roles==page){refreshRoles(it.key());break;}
    });
}
GamepadNetplay::~GamepadNetplay(){delete root_.data();}
bool GamepadNetplay::active()const{return opened_&&ui_&&ui_->isVisible();}
void GamepadNetplay::show(){
    if(!ui_||!ui_->isVisible())return;
    opened_=true;lobby_.applyLobbyState();refresh();ui_->openPage(root_);
}
void GamepadNetplay::close(){if(ui_&&root_)ui_->dismissPage(root_);opened_=false;}
QAction* GamepadNetplay::information(QMenu* menu,const QString& name){
    auto* a=menu->addAction(QString());a->setObjectName(name);a->setEnabled(false);a->setProperty("gamepadInformation",true);return a;
}
QAction* GamepadNetplay::button(QMenu* menu,QAbstractButton* control){
    auto* a=menu->addAction(control->text());a->setObjectName(control->objectName());a->setCheckable(control->isCheckable());
    a->setProperty("gamepadHint",control->toolTip());
    if(control==lobby_.selectRom_)a->setProperty("gamepadOpensDialog",true);
    updates_.push_back([a,control]{a->setText(control->text());a->setVisible(!control->isHidden());a->setEnabled(control->isEnabled());if(a->isCheckable())a->setChecked(control->isChecked());});
    connect(a,&QAction::triggered,this,[this,control]{if(!active()||!control->isEnabled()||control->isHidden())return;control->click();refresh();});return a;
}
int GamepadNetplay::row(const QString& id)const{
    auto* table=lobby_.participants_;
    for(int i=0;i<table->rowCount();++i)if(table->item(i,0)&&table->item(i,0)->data(Qt::UserRole).toString()==id)return i;
    return -1;
}
void GamepadNetplay::refreshRoles(const QString& id){
    const auto peer=peers_.value(id);if(!peer.roles)return;
    const int n=row(id);auto* combo=n<0?nullptr:qobject_cast<QComboBox*>(lobby_.participants_->cellWidget(n,1));
    const int count=combo?combo->count():0;
    bool rebuild=peer.roles->actions().size()!=count;
    for(int i=0;!rebuild&&i<count;++i)rebuild=peer.roles->actions()[i]->data()!=combo->itemData(i);
    if(rebuild){
        peer.roles->setProperty("gamepadRebuilding",true);peer.roles->clear();
        for(int i=0;i<count;++i){auto* a=peer.roles->addAction(combo->itemText(i));a->setData(combo->itemData(i));a->setCheckable(true);
            connect(a,&QAction::triggered,this,[this,id,a]{
                const int n=row(id);if(!active()||n<0)return;
                auto* box=qobject_cast<QComboBox*>(lobby_.participants_->cellWidget(n,1));if(!box||!box->isEnabled())return;
                const int index=box->findData(a->data());if(index>=0)box->setCurrentIndex(index);
                if(peers_.contains(id)&&ui_)ui_->dismissPage(peers_.value(id).roles);
            });
        }
        peer.roles->setProperty("gamepadRebuilding",false);
    }
    for(int i=0;i<count;++i){auto* a=peer.roles->actions()[i];a->setText(combo->itemText(i));a->setChecked(combo->currentIndex()==i);}
}
void GamepadNetplay::refreshPeers(){
    auto* table=lobby_.participants_;QSet<QString> ids;
    for(int n=0;n<table->rowCount();++n){
        auto* name=table->item(n,0);if(!name)continue;const auto id=name->data(Qt::UserRole).toString();if(id.isEmpty())continue;ids.insert(id);
        if(!peers_.contains(id)){
            Peer peer;peer.page=participants_->addMenu(name->text());peer.page->setObjectName("gamepadNetplayPeer"+id);
            peer.page->menuAction()->setProperty("peerId",id);
            peer.status=information(peer.page);peer.roles=peer.page->addMenu(t("Роль"));peer.roles->setObjectName("gamepadNetplayRoles"+id);
            for(auto* control:{lobby_.kick_,lobby_.sessionBan_,lobby_.permanentBan_}){
                auto* confirm=peer.page->addMenu(control->text());confirm->setProperty("gamepadDefaultBack",true);
                auto* a=confirm->addAction(control->text());a->setObjectName(control->objectName());peer.moderation.push_back(confirm->menuAction());
                connect(a,&QAction::triggered,this,[this,id,control,confirm]{
                    const int n=row(id);if(!active()||n<0)return;
                    lobby_.participants_->selectRow(n);lobby_.updateModerationButtons();
                    if(control->isEnabled())control->click();
                    if(ui_)ui_->dismissPage(confirm);
                });
            }
            peers_.insert(id,peer);
        }
        auto& peer=peers_[id];peer.page->setTitle(name->text());
        const QString role=table->item(n,1)->text(),ready=table->item(n,2)->text(),ping=table->item(n,3)->text();
        peer.page->menuAction()->setProperty("gamepadSubtitle",role+" · "+ready+" · "+ping);
        peer.status->setText(ready+" · "+t("Пинг")+": "+ping);peer.status->setProperty("gamepadHint",table->item(n,3)->toolTip());
        peer.roles->setTitle(t("Роль")+": "+role);peer.roles->setEnabled(table->cellWidget(n,1)!=nullptr);
        const bool moderate=lobby_.state_.value("active").toBool()&&lobby_.state_.value("host").toBool()&&!name->data(Qt::UserRole+1).toBool();
        for(auto* a:peer.moderation){a->setEnabled(moderate);a->menu()->setProperty("gamepadHeading",a->text()+": "+name->text()+"?");}
        if(ui_->activePage()==peer.roles)refreshRoles(id);
    }
    for(auto it=peers_.begin();it!=peers_.end();){if(ids.contains(it.key())){++it;continue;}
        auto* page=it->page;ui_->dismissPage(page);participants_->removeAction(page->menuAction());page->deleteLater();it=peers_.erase(it);
    }
    participants_->setTitle(lobby_.participantsTitle_->text());
}
void GamepadNetplay::refresh(){
    if(!active())return;
    for(const auto& update:updates_)update();
    status_->setText(lobby_.status_->text());romName_->setText(lobby_.romName_->text());romStatus_->setText(lobby_.romStatus_->text());
    progress_->setVisible(!lobby_.progress_->isHidden());progress_->setText(t("Передача ROM")+QStringLiteral(": %1%").arg(lobby_.progress_->value()));
    address_->setText(lobby_.addressStatus_->text());address_->setVisible(!address_->text().isEmpty());
    const auto quality=lobby_.qualitySummary_->text().split('\n');
    qualityText_->setText(quality.value(0));qualityFrames_->setText(quality.value(1));qualityFrames_->setVisible(!qualityFrames_->text().isEmpty());
    quality_->setProperty("gamepadHint",lobby_.qualitySummary_->toolTip());
    refreshPeers();ui_->update();
}
