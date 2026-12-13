#include "ui/AudioOutput.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <thread>

namespace {
thread_local bool producerCallback = false;
void require(bool okay,const char* text) { if(!okay)throw std::runtime_error(text); }
template<class Predicate> void waitWithoutGui(Predicate predicate) {
    QElapsedTimer timer;timer.start();
    while(!predicate()&&timer.elapsed()<2000)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    require(predicate(),"audio worker did not make progress without GUI events");
}
}
int main(int argc,char**argv) {
    QCoreApplication app(argc,argv);
    try {
        std::atomic<int> workerFeedback{0},producerInvalidations{0};
        const auto gui=std::this_thread::get_id();
        AudioOutput audio;
        audio.setVolume(0);
        QObject::connect(&audio,&AudioOutput::clockFeedback,&app,
            [&](qint64,qint64,bool available) {
                if(available)return;
                const auto caller=std::this_thread::get_id();
                if(producerCallback)++producerInvalidations;
                else if(caller!=gui)++workerFeedback;
            },Qt::DirectConnection);
        // Stay below prefill: exercise a real worker without opening any device.
        audio.play(QByteArray(4,'x'),44100);
        waitWithoutGui([&]{return workerFeedback.load()>0;});
        const int before=workerFeedback.load();
        audio.clear();
        waitWithoutGui([&]{return workerFeedback.load()>before;});
        std::thread producer([&]{
            producerCallback=true;
            audio.play(QByteArray(4,'x'),48000);
            audio.clear();
            producerCallback=false;
        });
        producer.join();
        require(producerInvalidations==2,"producer invalidation was deferred through GUI");
        const QByteArray missing("kega-test-missing-device");
        audio.setOutputDeviceId(missing);
        require(audio.outputDeviceId()==missing,"missing device preference was discarded");
        audio.setOutputDeviceId({});
        require(audio.outputDeviceId().isEmpty(),"default device preference not restored");
        for(int profile:{1,2,0}) {
            audio.setLatencyProfile(AudioQueue::normalizeProfile(profile));
            require(int(audio.latencyProfile())==profile,"profile not updated");
        }
        audio.setMuted(true);audio.setVolume(37);audio.setMuted(false);
        // Menu cues use cached resources and a separate output, including while
        // the game is paused. They must never add bytes to the core PCM queue.
        for(const auto* name:{"move","confirm","back"}){
            QFile wav(QStringLiteral(":/menu-sounds/%1.wav").arg(QLatin1String(name)));
            require(wav.open(QIODevice::ReadOnly),"menu WAV missing from resources");
            const auto bytes=wav.readAll();require(bytes.startsWith("RIFF")&&bytes.size()<40000,"menu sample invalid or unbounded");
        }
        audio.setVolume(0);const auto pcmBefore=audio.diagnosticSnapshot();
        audio.setMenuSoundsEnabled(true);
        QElapsedTimer menuWait;menuWait.start();QJsonObject menuState;
        do {QCoreApplication::processEvents();menuState=audio.diagnosticSnapshot();
            if(menuState["menu_ready"].toInt()==3)break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }while(menuWait.elapsed()<3000);
        require(menuState["menu_ready"].toInt()==3,"menu samples did not preload");
        QElapsedTimer cueTime;cueTime.start();
        for(int i=0;i<3000;++i)audio.playMenuSound(MenuSound(i%3));
        require(cueTime.elapsed()<250,"menu cue submission blocked GUI");
        std::printf("Menu: %d cached samples, 3000 submissions in %lld ms\n",menuState["menu_ready"].toInt(),cueTime.elapsed());
        const auto pcmAfter=audio.diagnosticSnapshot();
        require(pcmAfter["input_bytes"]==pcmBefore["input_bytes"]&&pcmAfter["input_sha256"]==pcmBefore["input_sha256"],"menu cues changed core PCM");
        require(pcmAfter["menu_effects"].toInt()<=3&&pcmAfter["menu_playing"].toInt()==0,"muted menu allocated or played extra effects");
        // Opt in with an isolated output device. A sink can report ActiveState
        // forever without ever pulling a byte if the negotiated buffer is too small.
        if (app.arguments().contains(QStringLiteral("--menu-playback"))) {
            audio.setVolume(80);
            for (int i=0; i<9; ++i) {
                audio.playMenuSound(MenuSound(i%3));
                menuWait.restart();
                while (!audio.diagnosticSnapshot()["menu_consumed"].toBool()) {
                    require(menuWait.elapsed()<2000,"menu audio sink did not consume the cue");
                    QCoreApplication::processEvents();
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(160));
            }
            require(audio.diagnosticSnapshot()["input_bytes"]==pcmBefore["input_bytes"],"menu audio leaked into game PCM");
            audio.setVolume(0);
        }
        audio.setMenuSoundsEnabled(false);
        require(audio.diagnosticSnapshot()["menu_effects"].toInt()==0,"disabled menu retained sound outputs");
        audio.setMenuSoundsEnabled(true);
        // A concurrent producer may finish its call, but may not dereference a
        // deleted worker after shutdown. No GUI event pumping occurs here.
        std::atomic<bool> running{true};
        std::thread racing([&]{while(running.load()){audio.play({},44100);audio.clear();std::this_thread::yield();}});
        audio.shutdown();running=false;racing.join();
        audio.shutdown();audio.play(QByteArray(4,'x'),44100);audio.clear();
        for(int i=0;i<8;++i) {
            AudioOutput pending;
            pending.setOutputDeviceId(missing);
            pending.setLatencyProfile(AudioQueue::LatencyProfile::Stable);
            pending.play(QByteArray(4,'x'),44100);
            // Immediate destruction drains no audio and joins all worker threads.
        }
        std::puts("audio output tests passed: worker independent of GUI, direct invalidation, controls, concurrent shutdown and repeated lifecycle");
    } catch(const std::exception& e) {
        std::fprintf(stderr,"audio output tests failed: %s\n",e.what());return 1;
    }
}
