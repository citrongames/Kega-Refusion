#include "core/FramePacer.h"
#include "core/DisplayPacer.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <initializer_list>
void require(bool ok,const char* reason){if(!ok){std::fprintf(stderr,"FAIL: %s\n",reason);std::exit(1);}}
int main(){
 FramePacer p;const qint64 start=1000000000,period=16683350;p.reset(start);
 for(int i=1;i<=36000;++i){const qint64 ideal=start+i*period;const auto d=p.next(ideal-period+(i%7)*100000,period);require(d==ideal,"scheduler jitter accumulated into clock");}
 const qint64 late=start+40000*period;
 require(p.next(late,period)==late,"long stall causes catchup burst");
 require(p.next(late,period)==late+period,"deadline did not recover");
 for(int i=0;i<1000;++i){auto x=p.audioPeriodScale(late,late,100000,35000,true);require(x>=1 && x<=1.005,"full audio queue correction wrong");}
 for(int i=0;i<1000;++i){auto x=p.audioPeriodScale(late,late,0,35000,true);require(x>=.995 && x<=1.005,"empty audio queue correction unbounded");}
 require(p.audioPeriodScale(late+300000000,late,100000,35000,true)==1,"stale clock feedback changed speed");
 require(p.audioPeriodScale(late,late,100000,35000,false)==1,"missing device changed speed");
 // Simulate a device clock 0.2% faster/slower for ten minutes at PAL/NTSC.
 for(double fps:{50.0,59.9227})for(double drift:{-.002,.002}) {
  FramePacer sim;double queued=35000; qint64 now=start;
  for(int i=0;i<int(fps*600);++i){
   const double scale=sim.audioPeriodScale(now,now,qint64(queued),35000,true);
   queued+=1000000.0/fps-(1000000.0/fps)*scale*(1+drift);
   now+=qint64(1000000000.0/fps*scale);
   require(queued>10000 && queued<60000,"audio-clock drift escaped bounded queue");
  }
  require(std::abs(queued-35000)<5000,"clock drift failed to settle");
 }
 // Display phase must never replace the console clock or release two
 // consecutive inputs into the same scanout slot.
 for(double fps:{49.70,59.9227}) for(double hz:{50.,59.94,60.,75.,100.,120.,144.104,165.,240.})
 for(bool windowed:{false,true})
 for(int phase=0;phase<16;++phase)
 for(double drift:{-.002,0.,.002}) {
  FramePacer clock;DisplayPacer display;
  const auto refresh=qRound64(1e9/hz);
  qint64 now=start;
  clock.reset(now);
  double queued=35000;
  int adjusted=0;
  const int count=int(fps*180);
  for(int i=0;i<count;++i) {
   const auto ready=now+1200000;
   const auto scale=clock.audioPeriodScale(ready,ready,qint64(queued),35000,true);
   const auto frame=qRound64(1e9*scale/fps);
   const auto deadline=clock.next(ready,frame);
   const auto offset=phase*refresh/16;
   const auto blank=(now-offset)/refresh*refresh+offset;
   const auto wake=display.schedule(clock,ready,deadline,frame,blank,refresh,qint64(queued),windowed);
   if(wake!=deadline)++adjusted;
   if(hz<fps*.99) require(wake==deadline,"slower display throttled emulation");
   if(i>0) require(wake-now>frame/3 && wake-now<frame*22/10,"display feedback caused a burst or stall");
   queued+=1e6/fps-(wake-now)*.001*(1+drift);
   require(queued>0 && queued<65000,"display correction exhausted audio headroom");
   now=wake;
  }
  if(windowed && hz>fps*2.02) require(!adjusted,"fast desktop clock changed input pacing");
  if(hz>fps && drift==0. && (!windowed || hz<fps*1.98)) require(adjusted>count/2,"display corrections missing");
  require(std::abs((now-start)*1.e-9*(1+drift)-count/fps)<.04,"display changed game speed");
 }
 {
  FramePacer clock;DisplayPacer display;
  const qint64 frame=16688000;
  clock.reset(start);
  auto deadline=clock.next(start,frame);
  require(display.schedule(clock,start,deadline,frame,0,0,0)==deadline,"unsupported display affected timing");
  require(display.schedule(clock,start,deadline,frame,start-5*frame,period,35000)==deadline,"stale display after pause");
  require(display.schedule(clock,start,deadline,frame,start+5*frame,period,35000)==deadline,"invalid display time");
  // Switching to fullscreen must not consume the audio reserve to wait
  // for old desktop buffers. The presentation path owns those buffers.
  FramePacer other; DisplayPacer fullscreen;
  other.reset(start);
  const auto aligned=fullscreen.schedule(other,start,other.next(start,frame),frame,start,period,60000);
  require(std::abs(aligned-deadline)<=period/2,"fullscreen added a fixed startup delay");
  const auto first=display.schedule(clock,start,deadline,frame,start,period,0);
  require(first<=deadline+period/2,"low audio forced startup wait");
  deadline=clock.next(first,frame);
  const auto moved=display.schedule(clock,first,deadline,frame,first,6944444,35000);
  require(std::abs(moved-deadline)<=3472222,"monitor change kept old timing");
 }
 std::puts("Frame pacing: jitter, stall recovery, PAL/NTSC device drift and feedback fallback passed");
}
