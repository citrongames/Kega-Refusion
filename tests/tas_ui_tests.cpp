#include "ui/TasEditorDialog.h"
#include <QApplication>
#include <QTableView>
#include <QAbstractItemModel>
#include <QElapsedTimer>
#include <QComboBox>
#include <QToolButton>
#include <QMenu>
#include <QPushButton>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QSettings>
#include "i18n/Localization.h"
#include <cstdio>
#include <stdexcept>
void require(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
int main(int argc,char** argv) {
    QApplication app(argc,argv);
    try {
        QTemporaryDir settings;{QSettings ini(settings.filePath("settings.ini"),QSettings::IniFormat);ini.setValue("ui/language",argc>1?QString::fromLocal8Bit(argv[1]):QStringLiteral("en"));}
        Localization::initialize(QCoreApplication::applicationDirPath(),settings.path());
        TasEditorDialog dialog;QVector<TasCommand> commands;
        QObject::connect(&dialog,&TasEditorDialog::command,&app,[&](const TasCommand& c){commands.push_back(c);});
        dialog.show();app.processEvents();
        TasSnapshot state;state.active=true;state.frames=MovieTape::MaxFrames;state.metadata={{"playerCount",2}};
        state.topology.players[0].device=InputDisplayDevice::MegaDrive6;
        state.topology.players[1].device=InputDisplayDevice::Mouse;
        state.rows.resize(128);state.viewRequest=1000;state.frameValid=true;dialog.setSnapshot(state);app.processEvents();
        auto* grid=dialog.findChild<QTableView*>("tasGrid");require(grid,"table missing");auto* model=grid->model();
        require(model->rowCount()==8192 && model->columnCount()<32,"virtual table expanded or wrong devices");
        require(!(dialog.windowFlags()&Qt::WindowMaximizeButtonHint),"auxiliary maximize enabled");
        commands.clear();QElapsedTimer clock;clock.start();for(int i=0;i<100;++i){state.position=i;dialog.setSnapshot(state);app.processEvents();}
        require(commands.size()<10,"status generated redundant row requests");
        const std::pair<InputDisplayDevice,std::vector<int>> layouts[]={
            {InputDisplayDevice::MegaDrive3,{4,5,6,7,1,0,8,3}},
            {InputDisplayDevice::MegaDrive6,{4,5,6,7,1,0,8,10,9,11,2,3}},
            {InputDisplayDevice::MasterSystem,{4,5,6,7,0,8,3}},
            {InputDisplayDevice::SG1000,{4,5,6,7,0,8}},
            {InputDisplayDevice::LightPhaser,{1,2}}, {InputDisplayDevice::Menacer,{1,0,8,3,2}},
            {InputDisplayDevice::Justifier,{1,3,2}}, {InputDisplayDevice::Mouse,{1,0,8,3}},
            {InputDisplayDevice::Paddle,{0}}, {InputDisplayDevice::SportsPad,{0,8,3}}};
        for(const auto& layout:layouts) {
            state.topology.players[0].device=layout.first;state.topology.players[1].device=InputDisplayDevice::None;
            dialog.setSnapshot(state);
            for(size_t i=0;i<layout.second.size();++i) {
                commands.clear();require(model->setData(model->index(0,int(i)+1),Qt::Checked,Qt::CheckStateRole),"set button cell");
                require(commands.size()==1 && commands[0].kind==TasCommand::Buttons && commands[0].mask==(1u<<layout.second[i]),"device button mapping mismatch");
            }
        }
        state.topology.players[0].device=InputDisplayDevice::GameGear;state.topology.players[1].device=InputDisplayDevice::None;
        dialog.setSnapshot(state);require(model->columnCount()==9,"Game Gear columns use MD pad");
        state.metadata={{"playerCount",4}};
        for(unsigned p=0;p<4;++p)state.topology.players[p].device=InputDisplayDevice::MegaDrive3;
        dialog.setSnapshot(state);
        auto* players=dialog.findChild<QToolButton*>("tasPlayers");require(players,"player groups missing");
        for(const auto& name:{"tasPlayer2","tasPlayer4"}) {
            QAction* found=nullptr;for(auto* a:players->menu()->actions())if(a->objectName()==QLatin1String(name))found=a;
            require(found,"player action missing");found->trigger();
        }
        require(model->columnCount()==18,"independent player group hiding failed");
        commands.clear();QPushButton* record=nullptr;
        for(auto* b:dialog.findChildren<QPushButton*>())if(b->text()==Localization::text(QStringLiteral("Запись поверх")))record=b;
        require(record,"record action missing");record->click();
        require(commands.size()==1 && commands[0].kind==TasCommand::Record && commands[0].mask==5,"record selected player subset failed");
        players->menu()->actions().front()->trigger();
        for(unsigned p=1;p<4;++p)state.topology.players[p].device=InputDisplayDevice::None;
        state.metadata={{"playerCount",1},{"picoProfile",1}};state.topology.players[0].device=InputDisplayDevice::Pico;
        dialog.setSnapshot(state);
        for(int c=1;c<model->columnCount();++c)require(!model->headerData(c,Qt::Horizontal).toString().contains(" lo"),"raw Pico byte in UI");
        state.metadata={{"playerCount",2}};state.frames=300;state.position=10;state.rows[10].buttons[0]=1u<<8;
        state.topology.players[0].device=InputDisplayDevice::MegaDrive6;state.topology.players[1].device=InputDisplayDevice::MegaDrive3;
        dialog.setSnapshot(state);app.processEvents();
        if(argc>2)require(dialog.grab().save(QString::fromLocal8Bit(argv[2])),"save UI preview");
        state.active=false;state.dirty=false;dialog.setSnapshot(state);dialog.close();
        std::printf("TAS virtual UI/device columns: 100 updates %.2f ms\n",clock.nsecsElapsed()/1e6);return 0;
    }catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
