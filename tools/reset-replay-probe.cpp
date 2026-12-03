#include "core/LibretroHost.h"
#include "core/SegaCdBios.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QFile>
#include <QDir>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {
void require(bool ok,const QString& error){if(!ok)throw std::runtime_error(error.toStdString());}
QByteArray digest(const QByteArray& data){return QCryptographicHash::hash(data,QCryptographicHash::Sha256);}
QByteArray picture(const QImage& image){return digest(QByteArray(reinterpret_cast<const char*>(image.constBits()),image.sizeInBytes()));}
}
int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);auto args=app.arguments();
    if(args.size()!=4 && args.size()!=5){std::fprintf(stderr,"usage: reset_replay_probe CORE BIOS_DIRECTORY ROM [PREVIOUS_CORE]\n");return 2;}
    try {
        QTemporaryDir tmp;require(tmp.isValid(),"temporary directory failed");QString error;
        SegaCdBios::importDirectory(args[2],tmp.path(),error);error.clear();
        QByteArray previousAnchor;
        if(args.size()==5) {
            LibretroHost previous(args[4],tmp.path());require(previous.load(args[3],error),error);
            for(int i=0;i<180;++i)previous.runFrame(true,true);
            previousAnchor=previous.captureMovieState();require(!previousAnchor.isEmpty(),"previous core capture failed");
        }
        LibretroHost host(args[1],tmp.path());require(host.load(args[3],error),error);
        if(!previousAnchor.isEmpty()) require(host.restoreMovieState(previousAnchor,error),error);
        for(int i=0;i<180;++i)host.runFrame(true,true);
        const auto anchor=host.captureMovieState();require(!anchor.isEmpty(),"capture failed");
        const auto run=[&]{
            QByteArray trace;
            for(int i=0;i<60;++i){
                if(i==0 || i==7 || i==23)host.reset();
                host.runFrame(true,true);
                trace+=picture(host.frame());trace+=digest(host.audio());
            }
            trace+=digest(host.captureMovieState());return trace;
        };
        const auto reference=run();bool equal=true;int differingRuns=0;
        for(int repeat=0;repeat<4;++repeat){
            for(int i=0;i<repeat*17+9;++i)(void)std::rand();
            require(host.restoreMovieState(anchor,error),error);
            if(run()!=reference){equal=false;++differingRuns;}
        }
        // New power-on state and normal frame execution must not consume reset RNG.
        QJsonObject result{{"game",args[3]},{"fps",host.fps()},{"is_cd",host.isCd()},
            {"legacy_state_loaded",!previousAnchor.isEmpty()},{"reset_restore_identical",equal},{"differing_repeats",differingRuns},{"repeats",4},
            {"sequence_sha256",QString::fromLatin1(digest(reference).toHex())}};
        std::puts(QJsonDocument(result).toJson(QJsonDocument::Compact).constData());return equal?0:1;
    }catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
