#include "core/LibretroHost.h"
#include "net/NetplayTimeline.h"
#include "ui/ScKeyboardWidget.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QFile>
#include <QKeyEvent>
#include <QTemporaryDir>
#include <cstdio>

#define CHECK(expr) do { if(!(expr)) { std::fprintf(stderr,"line %d: %s (%s)\n",__LINE__,#expr,qPrintable(error));return 1;} } while(0)

int main(int argc,char** argv) {
    QApplication app(argc,argv);
    QString error;
    QTemporaryDir tmp;
    CHECK(tmp.isValid() && argc==2);
    LibretroHost host(argv[1],tmp.path());
    // Original Z80 probe. Configure mode 0, select row 0, then set C0
    // using BSR. Save both reads and the current row in internal RAM.
    QByteArray image(8192,'\0');
    auto program=QByteArray::fromHex(
        "f3 3e92 d3df 3e00 d3de dbdc 3200c0 dbdd 3201c0 "
        "3e01 d3df dbdc 3202c0 dbde 3203c0 "
        "3e06 d3de dbdd 3204c0 c30100");
    image.replace(0,program.size(),program);
    auto write=[&](QString path) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(image)==image.size();
    };
    auto sc=tmp.filePath("keyboard.sc");
    auto sg=tmp.filePath("game.sg");
    CHECK(write(sc) && write(sg));
    CHECK(host.load(sc,error) && host.isSC3000());
    QAction capture;
    capture.setCheckable(true);
    ScKeyboardWidget desktop(nullptr,false,capture);
    ScKeyboardWidget panel(nullptr,true,capture);
    MovieInput input;
    input.pico[0]=ScKeyboard::Tag;
    panel.changed=[&](QByteArray data){std::memcpy(input.pico.data()+1,data.data(),data.size());};
    QKeyEvent key(QEvent::KeyPress,Qt::Key_Q,Qt::NoModifier);
    QKeyEvent esc(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
    QKeyEvent shortcut(QEvent::ShortcutOverride,Qt::Key_F5,Qt::NoModifier);
    auto* box=desktop.findChild<QCheckBox*>();
    desktop.show();
    CHECK(box && !box->isChecked() && !desktop.physical(&key));
    desktop.changed=panel.changed;
    box->click();
    CHECK(capture.isChecked() && desktop.physical(&key) && ScKeyboard::held(input.pico.data(),1));
    desktop.close();
    CHECK(capture.isChecked() && !desktop.isVisible());
    CHECK(desktop.physical(&key) && ScKeyboard::held(input.pico.data(),1));
    CHECK(desktop.physical(&shortcut) && shortcut.isAccepted());
    CHECK(desktop.physical(&esc) && !capture.isChecked() && !box->isChecked());
    CHECK(!ScKeyboard::held(input.pico.data(),1) && !desktop.physical(&key));
    desktop.show();
    capture.setChecked(true);
    CHECK(box->isChecked() && desktop.physical(&esc) && desktop.isVisible());
    desktop.close();
    panel.confirm(true);
    CHECK(ScKeyboard::held(input.pico.data(),0) && !panel.physical(&key));
    capture.setChecked(true);
    CHECK(panel.physical(&key) && ScKeyboard::held(input.pico.data(),1));
    CHECK(panel.physical(&esc) && ScKeyboard::held(input.pico.data(),0));
    CHECK(!ScKeyboard::held(input.pico.data(),1));
    panel.confirm(false);
    capture.setChecked(true);
    CHECK(panel.physical(&key) && ScKeyboard::held(input.pico.data(),1));
    panel.navigate(MenuNavigation::Right);
    panel.confirm(true);
    CHECK(ScKeyboard::held(input.pico.data(),12));
    MovieInput shift, decoded;
    ScKeyboard::set(shift.pico.data(),83,true);
    CHECK(NetplayTimeline::parseInput(NetplayTimeline::inputBytes(input),decoded) && decoded==input);
    auto merged=NetplayTimeline::merge({{1,decoded},{1,shift}});
    CHECK(ScKeyboard::held(merged.pico.data(),83));
    auto bad=merged; bad.pico.back()=1;
    CHECK(!MovieTape::validInput(bad));
    CHECK(!NetplayTimeline::parseInput(NetplayTimeline::inputBytes(bad),decoded));
    MovieTape tape;
    auto initial=host.captureMovieState();
    CHECK(host.movieConfiguration().contains("scProfile"));
    CHECK(tape.create(host.movieConfiguration(),initial,error));
    CHECK(tape.append(merged,error) && tape.save(tmp.filePath("keys.krm"),error));
    MovieTape loaded;
    CHECK(loaded.load(tmp.filePath("keys.krm"),error) && loaded.inputAt(0,decoded) && decoded==merged);
    NetplayTimeline::apply(host,decoded);
    host.runFrame();
    unsigned char ram[5]{};
    auto read=[&]{return host.inspectionRead(0,KR_MEM_ZRAM,0,ram,sizeof ram);};
    CHECK(read() && ram[0]==0xfd && (ram[1]&15)==15 && ram[2]==0xfe && ram[3]==1 && (ram[4]&15)==7);
    auto snapshot=host.captureRewindState();
    CHECK(!snapshot.isEmpty());
    panel.confirm(false);
    panel.releaseKeys();
    host.setAccessoryInput(input.pico);
    host.runFrame();
    CHECK(read() && ram[0]==255 && ram[2]==255 && (ram[4]&15)==15);
    CHECK(host.restoreRewindState(snapshot));
    host.runFrame();
    CHECK(read() && ram[0]==0xfd && ram[2]==0xfe && (ram[4]&15)==7);
    CHECK(host.restoreMovieState(initial,error));
    host.setAccessoryInput(merged.pico);
    host.runFrame();
    CHECK(host.captureRewindState()==snapshot);
    CHECK(host.load(sg,error) && !host.isSC3000());
    host.runFrame();
    CHECK(read() && ram[0]==255 && ram[2]==255);
    CHECK(host.load(sc,error) && host.isSC3000());
    host.runFrame();
    CHECK(read() && ram[0]==255 && ram[2]==255);
    std::puts("SC-3000 matrix, BSR, UI, movie, network input, restore, SG switch OK");
}
