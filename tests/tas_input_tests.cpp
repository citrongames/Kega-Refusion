#include "core/TasInputEditor.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QFile>
#include <algorithm>
#include <cstdio>
#include <limits>
#include <random>
#include <stdexcept>

namespace {
void require(bool ok,const char* text) {if(!ok)throw std::runtime_error(text);}
MovieInput value(unsigned n) {
    MovieInput in;
    for(unsigned p=0;p<MaxControllerPlayers;++p)in.buttons[p]=quint16((n+p*7)&0xfff);
    in.aim[0]=quint64(n)<<16|quint16(-int(n));
    in.aim[1]=0x100000000ULL|n;
    in.pico[0]=1;in.pico[1]=quint8(n%8);in.pico[2]=quint8(n%32);
    in.pico[17]=quint8(n);in.pico[19]=quint8(n%11);
    in.commands=(n%7==0)?MovieTape::SoftReset:0;
    return in;
}
MovieTape tapeFrom(const std::vector<MovieInput>& input) {
    MovieTape tape;QString error;
    require(tape.create({{"frameRate",50.0},{"fixture","tas"}},"initial",error),qPrintable(error));
    for(const auto& in:input)require(tape.append(in,error),qPrintable(error));
    return tape;
}
void compare(const TasInputEditor& editor,const std::vector<MovieInput>& expected) {
    require(editor.size()==expected.size(),"length mismatch");
    MovieInput in;
    for(size_t i=0;i<expected.size();++i)
        require(editor.inputAt(i,in) && in==expected[i],"input mismatch");
    require(!editor.inputAt(editor.size(),in),"end is not a frame");
}
void differential() {
    QString error;TasInputEditor editor(16*1024*1024,10000);
    std::vector<MovieInput> model;
    for(unsigned i=0;i<380;++i)model.push_back(value(i));
    auto tape=tapeFrom(model);require(editor.importTape(tape,error),qPrintable(error));
    std::vector<std::vector<MovieInput>> history{model};
    std::mt19937 rng(19394);
    for(unsigned op=0;op<600;++op) {
        const quint64 revision=editor.lastChange().revision;
        const size_t first=rng()%(model.size()+1),count=std::min(size_t(rng()%12),model.size()-first);
        switch(rng()%4) {
        case 0: {
            std::vector<TasInputEditor::Span> inserted;
            const unsigned n=rng()%8;
            for(unsigned i=0;i<n;++i)inserted.push_back({value(rng()%1000),1+rng()%4});
            require(editor.splice(first,count,inserted,error),qPrintable(error));
            model.erase(model.begin()+first,model.begin()+first+count);
            size_t pos=first;
            for(const auto& span:inserted) {model.insert(model.begin()+pos,size_t(span.frames),span.input);pos+=span.frames;}
            break;
        }
        case 1: {
            const unsigned player=rng()%MaxControllerPlayers;const quint16 mask=quint16(1u<<(rng()%12));
            const bool on=rng()%2;
            require(editor.setButtons(first,count,player,mask,on,error),qPrintable(error));
            for(size_t i=first;i<first+count;++i)
                model[i].buttons[player]=on?quint16(model[i].buttons[player]|mask):quint16(model[i].buttons[player]&~mask);
            break;
        }
        case 2: {
            const qint64 delta=qint64(rng()%(model.size()-count+1))-qint64(first);
            const unsigned player=rng()%MaxControllerPlayers;const quint16 mask=0x5a;
            auto old=model;
            require(editor.shiftButtons(first,count,delta,player,mask,error),qPrintable(error));
            for(size_t i=first;i<first+count;++i)model[i].buttons[player]&=quint16(~mask);
            for(size_t i=0;i<count;++i) {
                auto& v=model[size_t(qint64(first)+delta)+i].buttons[player];
                v=quint16((v&~mask)|(old[first+i].buttons[player]&mask));
            }
            break;
        }
        default:
            if(first<model.size()) {
                const auto input=value(rng()%1000);
                require(editor.setInput(first,input,error),qPrintable(error));model[first]=input;
            }
            break;
        }
        compare(editor,model);
        if(editor.lastChange().revision!=revision)history.push_back(model);
    }
    for(size_t i=history.size()-1;i>0;--i) {require(editor.undo(),"missing undo");compare(editor,history[i-1]);}
    require(!editor.undo(),"extra undo");
    for(size_t i=1;i<history.size();++i) {require(editor.redo(),"missing redo");compare(editor,history[i]);}
    require(!editor.redo(),"extra redo");
    MovieTape exported;require(editor.exportTape(exported,error),qPrintable(error));
    require(exported.initialState()==tape.initialState() && exported.metadata()==tape.metadata(),"metadata changed");
    require(exported.resumeState().isEmpty(),"stale resume state");
    QTemporaryDir tmp;const auto path=tmp.filePath("edited.krm");
    require(exported.save(path,error),qPrintable(error));
    MovieTape loaded;require(loaded.load(path,error),qPrintable(error));
    TasInputEditor roundtrip;require(roundtrip.importTape(loaded,error),qPrintable(error));compare(roundtrip,model);
    require(editor.undo(),"undo before branch");
    require(editor.splice(0,0,{{value(99),1}},error),qPrintable(error));
    require(!editor.canRedo(),"old redo after new edit");
    auto revision=editor.lastChange().revision;
    auto invalid=value(1);invalid.commands=0x80;
    require(!editor.setInput(0,invalid,error),"bad command accepted");
    require(!editor.splice(0,0,{{value(1),0}},error),"zero span accepted");
    require(!editor.shiftButtons(0,1,std::numeric_limits<qint64>::min(),0,1,error),"negative shift overflow");
    require(!editor.shiftButtons(0,1,std::numeric_limits<qint64>::max(),0,1,error),"positive shift overflow");
    require(!editor.splice(std::numeric_limits<quint64>::max(),1,{},error),"range overflow");
    require(editor.lastChange().revision==revision,"failed edit changed revision");
}
void boundariesAndClipboard() {
    QString error;TasInputEditor editor;
    auto tape=tapeFrom({value(1),value(2),value(3)});
    require(tape.setResumeState("old resume",3,error),qPrintable(error));
    require(editor.importTape(tape,error),qPrintable(error));
    std::vector<TasInputEditor::Span> clipboard;
    require(editor.copyRange(1,2,clipboard,error),qPrintable(error));
    require(editor.splice(0,0,clipboard,error),qPrintable(error));
    compare(editor,{value(2),value(3),value(1),value(2),value(3)});
    require(editor.undo(),"clipboard undo");
    const auto revision=editor.lastChange().revision;
    require(editor.setInput(0,value(1),error) && editor.canRedo(),"no-op cleared redo");
    require(editor.lastChange().revision==revision,"no-op invalidated cache");
    require(editor.splice(0,3,{},error),qPrintable(error));
    require(!editor.canRedo() && editor.size()==0,"branch or erase all");
    require(editor.undo(),"erase all undo");compare(editor,{value(1),value(2),value(3)});
    MovieTape exported;require(editor.exportTape(exported,error),qPrintable(error));
    require(exported.resumeState().isEmpty() && tape.resumeState()=="old resume","resume invalidation touched source");
    require(!tape.appendRepeated(value(1),0,error) && tape.size()==3,"zero append changed tape");
    require(!tape.appendRepeated(value(1),MovieTape::MaxFrames,error) && tape.size()==3,"overflow append changed tape");
    bool visited=false;
    require(!tape.visitRuns(2,2,[&](const MovieInput&,quint64){visited=true;return true;}) && !visited,"invalid visit invoked callback");
}
void groupedEdits() {
    QString error;TasInputEditor editor(48000,3);
    const std::vector<MovieInput> original(200,value(1));
    require(editor.importTape(tapeFrom(original),error),qPrintable(error));
    editor.beginEditGroup();
    for(unsigned i=0;i<200;++i)require(editor.setInput(i,value(i+20),error),qPrintable(error));
    editor.endEditGroup();
    require(editor.inputBytesUsed()<=48000,"group exceeded memory budget");
    require(editor.undo(),"group undo");compare(editor,original);
    require(!editor.canUndo(),"group split into individual undo steps");
    require(editor.redo(),"group redo");
    editor.beginEditGroup();
    require(editor.splice(0,200,{},error),qPrintable(error));
    require(editor.splice(0,0,{{value(99),10}},error),qPrintable(error));
    editor.endEditGroup();
    require(editor.undo() && editor.size()==200,"group splice undo");
    require(editor.redo() && editor.size()==10,"group splice redo");
    editor.beginEditGroup();editor.endEditGroup();
    require(editor.undo() && editor.size()==200,"empty group changed undo");
}
void projectsAndBranches() {
    QString error;TasInputEditor editor;QTemporaryDir temp;
    std::vector<MovieInput> original;for(unsigned i=0;i<1000;++i)original.push_back(value(i%3));
    require(editor.importTape(tapeFrom(original),error),qPrintable(error));
    require(editor.setMarker(120,"Jump",error),qPrintable(error));
    const auto baseline=editor.inputBytesUsed();
    require(editor.saveBranch("Original",120,error),qPrintable(error));
    require(editor.inputBytesUsed()-baseline<1024,"branch copied timeline");
    require(editor.splice(100,0,{{value(99),30}},error),qPrintable(error));
    require(editor.markers()[0].frame==150,"insert did not move mark");
    require(editor.undo() && editor.markers()[0].frame==120,"undo did not restore mark");
    require(editor.redo() && editor.markers()[0].frame==150,"redo did not restore mark");
    require(editor.saveBranch("Alternative",150,error),qPrintable(error));
    const auto frozen=editor.freeze(321);const auto path=temp.filePath("project.krtas");
    require(TasInputEditor::saveProject(frozen,path,error),qPrintable(error));
    TasInputEditor restored;quint64 cursor=0;
    require(restored.loadProject(path,cursor,error),qPrintable(error));
    require(cursor==321 && restored.size()==1030 && restored.markers()[0].frame==150 && restored.branches().size()==2,"project roundtrip");
    auto modified=original;modified.insert(modified.begin()+100,30,value(99));compare(restored,modified);
    require(restored.loadBranch(restored.branches()[0].id,cursor,error),qPrintable(error));
    require(cursor==120 && restored.markers()[0].frame==120,"branch mark/cursor");compare(restored,original);
    require(restored.undo(),"branch undo");compare(restored,modified);
    require(restored.removeBranch(restored.branches()[1].id) && restored.branches().size()==1,"branch removal");
    // Frozen input remains immutable if the live project is changed or closed.
    editor.clear();const auto exported=temp.filePath("export.krm");require(TasInputEditor::exportFrozen(frozen,exported,error),qPrintable(error));
    MovieTape tape;require(tape.load(exported,error),qPrintable(error));require(tape.size()==1030,"frozen export changed");
    require(TasInputEditor::exportFrozen(frozen,exported,error),"explicit export could not replace prior export");
    QFile corrupt(path);require(corrupt.open(QIODevice::ReadWrite),"corrupt project open");require(corrupt.seek(corrupt.size()-1),"corrupt seek");corrupt.write("x",1);corrupt.close();
    const auto revision=restored.lastChange().revision;
    require(!restored.loadProject(path,cursor,error) && restored.lastChange().revision==revision,"corrupt project replaced document");compare(restored,modified);
    require(!QFile::exists(path+".bak"),"manual save created backup");
    std::puts("TAS projects/branches/markers passed");
}
void pinnedSnapshotBudget() {
    QString error;TasInputEditor editor(80*1024,256);std::vector<MovieInput> original(2000,value(1));
    require(editor.importTape(tapeFrom(original),error),qPrintable(error));
    TasInputEditor::FrozenPtr frozen;editor.beginEditGroup();
    for(unsigned n=0;n<2000;++n) {
        if(n==100)frozen=editor.freeze();
        const auto revision=editor.lastChange().revision;
        if(!editor.setInput(n,value(n+10),error))require(editor.lastChange().revision==revision,"rejected pinned edit changed document");
        require(editor.inputBytesUsed()<=80*1024,"frozen export let edit exceed budget");
    }
    editor.endEditGroup();frozen.reset();require(editor.undo(),"undo pinned edits");compare(editor,original);
}
void releasedSnapshotBudget() {
    QString error;TasInputEditor saved(80*1024,256),control(80*1024,256);
    const auto tape=tapeFrom(std::vector<MovieInput>(2000,value(1)));
    require(saved.importTape(tape,error) && control.importTape(tape,error),qPrintable(error));
    for(unsigned n=0;n<1000;++n) {
        // A finished save must release its budget reservation even while undo
        // still owns the same old version of the input.
        if(n%20==0){auto snapshot=saved.freeze();require(bool(snapshot),"freeze input");}
        const bool a=saved.setInput(n,value(n+10),error);
        const bool b=control.setInput(n,value(n+10),error);
        require(a==b,"finished save prevented pruning undo memory");
    }
}
void boundsAndPerformance() {
    QString error;MovieTape longTape;
    require(longTape.create({},"initial",error),qPrintable(error));
    require(longTape.appendRepeated(value(1),MovieTape::MaxFrames,error),qPrintable(error));
    TasInputEditor longEditor;
    QElapsedTimer clock;clock.start();
    require(longEditor.importTape(longTape,error),qPrintable(error));
    require(longEditor.setButtons(MovieTape::MaxFrames/2,1,0,0x80,true,error),qPrintable(error));
    require(longEditor.undo(),"long undo");
    MovieTape output;require(longEditor.exportTape(output,error),qPrintable(error));
    require(output.size()==MovieTape::MaxFrames && longEditor.inputBytesUsed()<64000,"expanded long run");
    std::printf("billion-frame hold: %.3f ms, %lld retained input bytes\n",clock.nsecsElapsed()/1e6,(long long)longEditor.inputBytesUsed());

    MovieTape alternating;require(alternating.create({},"initial",error),qPrintable(error));
    for(unsigned i=0;i<200000;++i)require(alternating.append(value(i%2+1),error),qPrintable(error));
    TasInputEditor editor;require(editor.importTape(alternating,error),qPrintable(error));
    const auto baseline=editor.inputBytesUsed();clock.restart();
    for(unsigned i=0;i<200;++i)require(editor.setInput(100000+i,value(i+100),error),qPrintable(error));
    require(editor.inputBytesUsed()<baseline*3,"undo copied full tapes");
    std::printf("200 local edits / 200k runs: %.3f ms, %lld -> %lld bytes\n",clock.nsecsElapsed()/1e6,(long long)baseline,(long long)editor.inputBytesUsed());
    editor.clear();require(!editor.valid() && editor.inputBytesUsed()==0,"clear retained input history");

    auto small=tapeFrom({value(1),value(2)});
    TasInputEditor limited(48000,3);require(limited.importTape(small,error),qPrintable(error));
    for(unsigned i=0;i<20;++i) {
        require(limited.setInput(0,value(i+100),error),qPrintable(error));
        require(limited.inputBytesUsed()<=48000,"history over budget");
    }
    unsigned undos=0;while(limited.undo())++undos;
    require(undos>0 && undos<=3,"undo limit");
    TasInputEditor tooSmall(20000);
    require(tooSmall.importTape(small,error),qPrintable(error));
    const auto rev=tooSmall.lastChange().revision;
    require(!tooSmall.setInput(0,value(88),error),"unundoable edit accepted");
    require(tooSmall.lastChange().revision==rev,"failed allocation changed timeline");
    compare(tooSmall,{value(1),value(2)});
}
}
int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    try {differential();boundariesAndClipboard();groupedEdits();projectsAndBranches();pinnedSnapshotBudget();releasedSnapshotBudget();boundsAndPerformance();std::puts("TAS input tests passed");return 0;}
    catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
