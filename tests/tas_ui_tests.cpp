#include "ui/TasEditorDialog.h"
#include <QApplication>
#include <QTableView>
#include <QAbstractItemModel>
#include <QElapsedTimer>
#include <QListWidget>
#include <QLabel>
#include <QCheckBox>
#include <QPainter>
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
    if(argc>3 && QByteArray(argv[3])=="dark") {
        app.setStyle("Fusion");QPalette palette;
        palette.setColor(QPalette::Window,QColor(40,42,45));palette.setColor(QPalette::WindowText,Qt::white);
        palette.setColor(QPalette::Base,QColor(29,31,34));palette.setColor(QPalette::AlternateBase,QColor(36,38,41));
        palette.setColor(QPalette::Text,Qt::white);palette.setColor(QPalette::Button,QColor(48,50,53));
        palette.setColor(QPalette::ButtonText,Qt::white);palette.setColor(QPalette::Highlight,QColor(45,99,150));
        palette.setColor(QPalette::HighlightedText,Qt::white);app.setPalette(palette);
    }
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
        const double updateMs=clock.nsecsElapsed()/1e6;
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
        state.metadata={{"playerCount",2}};state.frames=300;state.position=10;state.calculatedThrough=16;
        state.topology.players[0].device=InputDisplayDevice::MegaDrive6;state.topology.players[1].device=InputDisplayDevice::MegaDrive3;
        state.markers={{0,QStringLiteral("Start")},{10,QStringLiteral("Jump")},{60,QStringLiteral("Landing")}};
        for(int i=0;i<30;++i)state.rows[i].buttons[0]=(1u<<7)|((i>=8 && i<12)?1u<<8:0);
        state.rows[10].buttons[1]=1u<<0;
        state.branches={{1,8,300,QStringLiteral("First jump")},{2,10,300,QStringLiteral("Later jump")}};
        dialog.setSnapshot(state);app.processEvents();
        require(model->data(model->index(0,1),Qt::DisplayRole).toString().isEmpty(),"released button not blank");
        require(model->data(model->index(10,7),Qt::DisplayRole).toString()==QStringLiteral("C"),"pressed button label absent");
        auto* mode=dialog.findChild<QLabel*>("tasMode");require(mode,"transport mode missing");
        state.recording=true;state.playing=false;dialog.setSnapshot(state);
        require(mode->text()==Localization::text(QStringLiteral("Запись поверх — пауза")),"paused recording mode hidden");
        state.playing=true;dialog.setSnapshot(state);
        require(mode->text()==Localization::text(QStringLiteral("Запись поверх — идёт")),"active recording mode hidden");
        state.recording=false;state.playing=false;dialog.setSnapshot(state);
        auto* marks=dialog.findChild<QListWidget*>("tasMarkers");require(marks && marks->count()==3,"marker list missing");
        marks->setCurrentRow(1);const auto* retained=marks->currentItem();
        state.revision++;dialog.setSnapshot(state);require(marks->currentItem()==retained,"input edit rebuilt unchanged lists");
        commands.clear();
        for(auto* b:dialog.findChildren<QPushButton*>())if(b->text()==Localization::text(QStringLiteral("Перейти")) && b->parentWidget()==marks->parentWidget())b->click();
        require(commands.size()==1 && commands.front().kind==TasCommand::Seek && commands.front().first==10,"marker list navigation failed");
        auto* branches=dialog.findChild<QListWidget*>("tasBranches");require(branches && branches->count()==2,"branch list missing");
        branches->setCurrentRow(1);commands.clear();
        for(auto* b:dialog.findChildren<QPushButton*>())if(b->text()==Localization::text(QStringLiteral("Применить")))b->click();
        require(commands.size()==1 && commands.front().kind==TasCommand::LoadBranch && commands.front().first==2,"branch list selected wrong id");
        // A real drag still paints a whole input interval in one undo group.
        grid->scrollToTop();app.processEvents();commands.clear();
        const auto start=grid->visualRect(model->index(2,1)).center();const auto end=grid->visualRect(model->index(4,1)).center();
        QMouseEvent down(QEvent::MouseButtonPress,QPointF(start),QPointF(start),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent move(QEvent::MouseMove,QPointF(end),QPointF(end),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease,QPointF(end),QPointF(end),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(grid->viewport(),&down);QApplication::sendEvent(grid->viewport(),&move);QApplication::sendEvent(grid->viewport(),&up);
        require(commands.size()==4 && commands[0].kind==TasCommand::BeginGroup && commands[1].kind==TasCommand::Buttons &&
            commands[2].first==2 && commands[2].count==3 && commands[2].value==1 && commands[3].kind==TasCommand::EndGroup,"piano roll drag lost grouping or range");
        auto* toggle=dialog.findChild<QToolButton*>("tasLocationsToggle");auto* locations=dialog.findChild<QWidget*>("tasLocations");
        require(toggle && locations,"collapsible side panel missing");const int width=grid->width();toggle->click();app.processEvents();
        require(!locations->isVisible() && grid->width()>width,"hiding lists did not recover table width");toggle->click();app.processEvents();
        grid->scrollToTop();grid->selectionModel()->select(QItemSelection(model->index(13,1),model->index(15,4)),QItemSelectionModel::ClearAndSelect);
        if(argc>2)require(dialog.grab().save(QString::fromLocal8Bit(argv[2])),"save UI preview");
        state.active=false;state.dirty=false;dialog.setSnapshot(state);dialog.close();
        std::printf("TAS virtual UI/device columns: 100 updates %.2f ms\n",updateMs);return 0;
    }catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
