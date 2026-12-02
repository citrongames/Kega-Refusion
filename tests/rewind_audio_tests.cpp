#include "core/LibretroHost.h"
#include "core/RewindAudio.h"
#include "core/SegaCdBios.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QFile>
#include <cstdio>
#include <stdexcept>
#include <vector>
void check(bool value,const char* message) { if(!value)throw std::runtime_error(message); }
int main(int argc,char** argv) {
 QCoreApplication app(argc,argv);
 try {
  RewindAudio reverse;
  QByteArray ramp(800*4,Qt::Uninitialized);
  for(int i=0;i<800;++i) { const qint16 pair[2]={qint16(i*30-12000),qint16(12000-i*30)};std::memcpy(ramp.data()+i*4,pair,4); }
  const auto pcm=reverse.convert(ramp,44100);
  check(pcm.size()==ramp.size(),"reverse changed PCM duration");
  for(int i=44;i<800;++i)check(std::memcmp(pcm.constData()+i*4,ramp.constData()+(799-i)*4,4)==0,"reverse swapped stereo or sample order");
  reverse.reset();check(reverse.convert(ramp,44100)==pcm,"reset retained a previous game's tail");
  check(reverse.convert(QByteArray(768000,0),44100).isEmpty(),"unbounded PCM accepted");
  check(reverse.convert(QByteArray(7,0),44100).isEmpty(),"partial stereo frame accepted");
  QElapsedTimer pcmTimer;pcmTimer.start();qsizetype processed=0;
  for(int n=0;n<10000;++n)processed+=reverse.convert(ramp,44100).size();
  std::printf("PCM reverse+seam: %.3f us/frame (%lld bytes processed)\n",pcmTimer.nsecsElapsed()/1e7,(long long)processed);
  if(argc==1) {std::puts("PASS: reverse PCM stereo, seam reset, duration and bounds");return 0;}
  check(argc>=4,"usage: rewind_audio_tests CORE BIOS_DIR ROM [WARMUP] [32x]");
  QTemporaryDir temp;check(temp.isValid(),"temporary data directory");QString error;
  SegaCdBios::importDirectory(QString::fromLocal8Bit(argv[2]),temp.path(),error);error.clear();
  LibretroHost host(QString::fromLocal8Bit(argv[1]),temp.path());
  if(argc>5) {host.setExpansionDevices(ExpansionMode::Auto,ExpansionMode::Connected);host.setCd32xRamCart(Cd32xRamCart::MiB16);}
  check(host.load(QString::fromLocal8Bit(argv[3]),error),qPrintable(error));
  const int warmup=argc>4?QString::fromLocal8Bit(argv[4]).toInt():180;
  for(int i=0;i<warmup;++i) { host.setButtons(0, ((i>=180 && i<196)||(i>=480 && i<496)) ? (1u<<RETRO_DEVICE_ID_JOYPAD_START) : 0);host.runFrame(); }
  host.setButtons(0,0);
  struct Frame {QByteArray state,audio;};std::vector<Frame> frames;
  frames.push_back({host.captureRewindState(),{}});
  for(int i=0;i<32;++i) {host.runFrame();frames.push_back({host.captureRewindState(),host.audio()});}
  double elapsed[2]={};qsizetype maxPcm=0;int audible=0;int regeneratedEqual=0;
  for(int i=32;i>0;--i) {
   QByteArray nextState,nextAudio;QImage nextVideo;
   for(int pass=0;pass<2;++pass) {
    const int capture=pass ^ (i&1);
    QElapsedTimer timer;timer.start();host.beginRewindPreview();
    check(host.restoreRewindState(frames[i-1].state),"restore previous boundary");
    host.runRewindPreviewFrame(true,false,true,capture);
    const auto audio=host.audio();
    if(capture) {
     check(!audio.isEmpty(),"missing regenerated audio");
     regeneratedEqual+=audio==frames[i].audio;
     maxPcm=std::max(maxPcm,audio.size());
     const auto out=reverse.convert(audio,host.sampleRate());check(out.size()==audio.size(),"invalid regenerated PCM");
     for(char c:out)if(c){++audible;break;}
    } else check(audio.isEmpty(),"silent preview captured audio");
    check(host.restoreRewindState(frames[i].state),"restore canonical boundary");host.endRewindPreview();
    elapsed[capture]+=timer.nsecsElapsed()/1e6;
    host.runFrame();
    if(!pass) {nextState=host.captureRewindState();nextAudio=host.audio();nextVideo=host.frame();}
    else {check(nextState==host.captureRewindState(),"audio preview changed resumed machine state");check(nextAudio==host.audio(),"audio preview changed resumed sound");check(nextVideo==host.frame(),"audio preview changed resumed picture");}
   }
  }
  std::printf("PASS: %s fps=%.6f rate=%d frames=32 audible=%d regenerated_exact=%d max_pcm=%lld replay_silent_ms=%.3f replay_audio_ms=%.3f; resumed state/audio/video identical\n",argv[3],host.fps(),host.sampleRate(),audible,regeneratedEqual,(long long)maxPcm,elapsed[0],elapsed[1]);
 }catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
