#include "core/LibretroHost.h"
#include "core/MovieSession.h"
#include "core/TasInputEditor.h"
#include "core/TasPlayback.h"
#include "core/SegaCdBios.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <map>
#include <set>
#include <cstdio>
#include <stdexcept>

namespace {
void require(bool ok,const QString& error){if(!ok)throw std::runtime_error(error.toStdString());}
QByteArray hash(const QByteArray& data){return QCryptographicHash::hash(data,QCryptographicHash::Sha256);}
QByteArray picture(const QImage& image){return hash(QByteArray(reinterpret_cast<const char*>(image.constBits()),image.sizeInBytes()));}
}
int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);const auto args=app.arguments();
    if(args.size()!=4){std::fprintf(stderr,"usage: tas_seek_probe CORE BIOS_DIRECTORY ROM\n");return 2;}
    try {
        QTemporaryDir tmp;require(tmp.isValid(),"temporary directory failed");QString error;
        SegaCdBios::importDirectory(args[2],tmp.path(),error);error.clear();
        LibretroHost host(args[1],tmp.path());require(host.load(args[3],error),error);
        MovieSession movie(host,tmp.path());
        require(movie.startRecording(tmp.filePath("source.krm"),error,false),error);
        const std::set<quint64> targets{1,2,59,60,61,499,500,899,900,1199,1200};
        struct Sample {QByteArray state,picture,audio;};std::map<quint64,Sample> samples;
        QElapsedTimer clock;clock.start();
        for(quint64 frame=0;frame<1200;++frame) {
            MovieInput input;
            if(frame==180 || frame==181)input.buttons[0]=1u<<RETRO_DEVICE_ID_JOYPAD_START;
            if(frame>=600 && frame<750)input.buttons[0]=1u<<RETRO_DEVICE_ID_JOYPAD_RIGHT;
            require(movie.beforeFrame(input,error),error);host.runFrame(true,true);movie.afterFrame();
            if(targets.count(frame+1) || targets.count(frame))
                samples[frame+1]={hash(host.captureMovieState(false)),picture(host.frame()),hash(host.audio())};
        }
        const double linearMs=clock.nsecsElapsed()/1e6;
        MovieTape tape;require(movie.detachRecording(tape,error),error);
        TasInputEditor input;require(input.importTape(tape,error),error);
        TasPlayback seeker(host,movie,input);require(seeker.open(error),error);
        QJsonArray seeks;qsizetype peakBytes=0;double worstSlice=0;
        unsigned scriptCalls=0;
        host.captureScriptData=[&]{++scriptCalls;return QByteArray{};};
        host.restoreScriptData=[&](const QByteArray&){++scriptCalls;};
        for(quint64 frame:{1200,899,60,499,900,2,1199,59,61,500,1}) {
            clock.restart();require(seeker.seek(frame,error),error);
            while(seeker.status().seeking) {
                QElapsedTimer slice;slice.start();
                require(seeker.advance(error)!=TasPlayback::Result::Failed,error);
                worstSlice=std::max(worstSlice,slice.nsecsElapsed()/1e6);
                peakBytes=std::max(peakBytes,seeker.status().cacheBytes);
            }
            const double elapsed=clock.nsecsElapsed()/1e6;
            const auto& expected=samples.at(frame);
            require(hash(host.captureMovieState(false))==expected.state,QString("state differs at %1").arg(frame));
            require(picture(host.frame())==expected.picture,QString("picture differs at %1").arg(frame));
            require(host.audio().isEmpty(),"intermediate audio escaped");
            require(host.flushSaveRam(error),error);
            if(frame<1200) {
                require(movie.beforeFrame({},error),error);host.runFrame(true,true);movie.afterFrame();
                require(hash(host.audio())==samples.at(frame+1).audio,QString("continuation PCM differs at %1").arg(frame+1));
                require(hash(host.captureMovieState(false))==samples.at(frame+1).state,"continuation state differs");
            }
            seeks.append(QJsonObject{{"frame",double(frame)},{"elapsed_ms",elapsed},{"cached_bytes",double(seeker.status().cacheBytes)}});
        }
        require(scriptCalls==0,"seek invoked external script state callbacks");
        host.captureScriptData={};host.restoreScriptData={};
        require(seeker.close(error),error);
        require(seeker.status().cacheBytes==0,"cache retained after closing");
        QJsonObject result{{"game",args[3]},{"fps",host.fps()},{"linear_1200_ms",linearMs},
            {"peak_cache_bytes",double(peakBytes)},{"worst_slice_ms",worstSlice},{"seeks",seeks},{"passed",true}};
        std::puts(QJsonDocument(result).toJson(QJsonDocument::Compact).constData());
    } catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
