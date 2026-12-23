#include "android/FramePresentation.h"
#include "android/ResourcePolicy.h"
#include "android/FrameCpuPolicy.h"
#include "android/TouchLayout.h"
#include "android/TouchFrame.h"
#include "android/TouchPointer.h"
#include "android/MenuGesture.h"
#include <cstdio>
#include <cstdlib>

static void check(bool valid,const char* why) {
    if(!valid) { std::fprintf(stderr,"%s\n",why); std::exit(1); }
}

int main() {
    {
        using Clock = AndroidVideo::PresentationClock;
        constexpr Clock::Time t = 5000000000LL;
        Clock clock;
        check(!clock.next(t, t, 0, 0), "invalid compositor interval");
        check(!clock.next(t, t - 50000000, 16666667, 5000000), "stale compositor timing");
        check(!clock.next(t, t, 16666667, -1), "unknown compositor latency");
        for (const int hz : {50, 60, 90, 120, 144}) {
            const Clock::Time period = 1000000000 / hz;
            // Vary the phase through an entire beat of the audio and display
            // clocks. Crossing the half-period must not move input by a frame.
            const auto nominal = t + period;
            const auto same = [&](Clock::Time frame, Clock::Time due) {
                return Clock::inputDeadline(t, nominal, frame, due, period) == nominal;
            };
            check(same(2 * period, t) && same(period / 2, t), "different frame rate must bypass alignment");
            check(same(period, t - 4 * period) && same(period, 0), "ignore stale display clock on resume");
            check(Clock::inputDeadline(t, nominal, period, t, 0) == nominal, "missing display interval");
            auto last = Clock::inputDeadline(t, nominal, period, t, period);
            check(last == nominal - period / 3, "allow time before compositor deadline");
            for (int i = 1; i <= 1000; ++i) {
                const auto due = t + i * period / 1000;
                const auto wake = Clock::inputDeadline(t, nominal, period, due, period);
                check(std::abs(wake - nominal) <= period * 3 / 8 + 1, "bounded input phase change");
                check(std::abs(wake - last) < period / 250, "discontinuity while clocks drift");
                last = wake;
            }
            check(last == nominal - period / 3, "no phase error accumulated after a beat");
            const auto latency = period / 2;
            auto deadline = t + period / 2;
            auto now = t + period / 20;
            Clock fresh;
            auto target = fresh.next(now, deadline, period, latency);
            check(target + period / 4 == deadline + latency + 2 * period, "first display slot");
            for (int i = 1; i < 180; ++i) {
                deadline += period;
                now = t + i * period + (i % 2 ? -period : period) / 20;
                const auto next = fresh.next(now, deadline, period, latency);
                check(next == target + period, "swap jitter must not repeat or skip a refresh");
                target = next;
            }
            now += 10 * period;
            const auto resumed = fresh.next(now, now + period / 8, period, latency);
            check(resumed > now && resumed < now + 3 * period + latency, "return after stall");

            Clock direct;
            check(!direct.current(t, t, 0, latency), "invalid direct interval");
            check(!direct.current(t, t - 2 * period, period, latency), "expired deadline");
            const auto due = t + 3 * period / 4;
            const auto first = direct.current(t, due, period, latency);
            check(first == due + latency - period / 4, "use the current compositor slot");
            for (int i = 1; i < 180; ++i) {
                direct.completed(period / 6);
                check(direct.current(t + i * period, due + i * period, period, latency)
                      == first + i * period, "steady direct presentation");
            }
            const auto restart = t + 200 * period;
            const auto close = restart + period / 8;
            check(direct.current(restart, close, period, latency)
                  == close + period + latency - period / 4, "defer an imminent deadline");
            check(direct.current(restart + period / 2, close + period, period, latency)
                  == close + 2 * period + latency - period / 4, "avoid duplicate refresh on jitter");

            Clock jitter;
            jitter.current(t, due, period, latency);
            // A nanosecond of measurement noise is not a new refresh mode.
            const auto late = t + period + period * 7 / 20;
            check(jitter.current(late, due + period, period + 1, latency)
                  == due + period + latency - (period + 1) / 4, "keep slot on interval noise");

            // After a gap the old cadence no longer dictates the next
            // deadline. If GPU work fits, do not build a queue on restart.
            Clock recovery;
            const auto open = t + period * 7 / 10;
            recovery.current(t, open, period, latency);
            for (int i = 0; i < 48; ++i) recovery.completed(period / 2);
            const auto expected = open + 2 * period + latency - period / 4;
            check(recovery.current(t + 2 * period, open + 2 * period, period, latency)
                  == expected, "avoid adding a refresh when rendering fits after a gap");
            check(recovery.current(t + 3 * period, open + 3 * period, period, latency)
                  == expected + period, "keep distinct slots after recovery");

            Clock load;
            load.current(t, due, period, latency);
            for (int i = 0; i < 40; ++i) load.completed(period * 2 / 3);
            check(load.current(t + period, due + period, period, latency)
                  == first + period, "keep cadence if completion still fits");
            for (int i = 0; i < 40; ++i) load.completed(period * 9 / 10);
            check(load.current(t + 2 * period, due + 2 * period, period, latency)
                  == first + 3 * period, "budget for slower GPU");
            for (int i = 0; i < 40; ++i) load.completed(period / 8);
            load.completed(-1);
            load.completed(8 * period);
            check(load.current(t + 3 * period, due + 3 * period, period, latency)
                  == first + 3 * period, "recover latency when GPU load decreases");
            const auto change = t + 4 * period;
            check(load.current(change, change + period / 3, period / 2, latency)
                  == change + period / 3 + latency - (period / 2) / 4, "refresh rate changed");
        }
    }

    {
        using Scores = std::array<unsigned,8>;
        const unsigned split = FrameCpuPolicy::threshold(Scores{1843,1843,1843,1843,2208,2208,2208,2208});
        check(split >= 1843 && split < 2208,"keep the complete performance cluster");
        check(FrameCpuPolicy::threshold(Scores{0,500,700,700,0,1000,0,500}) > 500,"non-contiguous allowed CPUs");
        check(!FrameCpuPolicy::threshold(Scores{}),"unknown CPU topology");
        check(!FrameCpuPolicy::threshold(Scores{900,900,900,900}),"uniform CPUs");
        check(!FrameCpuPolicy::threshold(Scores{900,900,900,1000}),"avoid a single prime CPU");
        check(!FrameCpuPolicy::threshold(Scores{950,950,1000,1000}),"near-identical scores");
        FrameCpuPolicy pressure;
        for(int i=0;i<60;++i) check(!pressure.busy(i%15 ? 5000 : -1,16689),"isolated late frames");
        for(int i=0;i<29;++i) check(!pressure.busy(1000,16689),"premature CPU selection");
        check(pressure.busy(0,16689),"sustained 32X load");
    }
    {
        AndroidResourcePolicy policy;
        for(int i=0;i<20;++i) {
            check(policy.leave(false),"first focus loss did not flush");
            check(!policy.leave(true)&&!policy.leave(true),"duplicate save while backgrounded");
            check(policy.resume()&&!policy.resume(),"resume after lock repeated or lost");
            check(policy.leave(false)&&!policy.resume(),"transient focus loss opened menu");
        }
        check(policy.defaultRewindMiB(true)==32 && policy.defaultRewindMiB(false)==64,"memory class");
        policy.pressure=true;
        check(policy.rewindMiB(64)==16 && policy.rewindMiB(16)==16,"trim budget");
        policy.pressure=false;
        check(policy.rewindMiB(96)==96,"preference lost after memory recovery");
    }
    {
        const TouchLayout trainer(800,400,100,ConsoleProfile::MegaDrive,{},ControllerType::HeartBeat);
        check(trainer.directional() && !trainer.active(2,true),"HeartBeat directional controls");
        for (const auto& k : trainer.buttons)
            if (k.id != 2) check(trainer.hit(k.center,false)==(1u<<k.id),"HeartBeat touch button");
        const TouchLayout normal(800,400,100,ConsoleProfile::MegaDrive,{});
        for (auto safe:{QMargins(44,0,0,0),QMargins(0,0,44,0)}) {
            const TouchLayout layout(800,400,100,ConsoleProfile::MegaDrive,{},ControllerType::Pad,safe);
            check(layout.pad.x()-1.45*layout.unit>=safe.left()-.01,"D-pad under camera");
            check(layout.bounds(layout.buttons[2]).right()<=800-safe.right()+.01,"C under camera");
            check(layout.hit(layout.buttons[2].center,true)==(1u<<8),"shifted C touch");
            check(layout.hit(layout.pad+QPointF(layout.unit,0),true)==128,"shifted D-pad touch");
            check(layout.buttons[6].center==normal.buttons[6].center,"center controls moved with camera");
            check(safe.left()?layout.buttons[2].center==normal.buttons[2].center:layout.pad==normal.pad,
                  "opposite controls moved with camera");
        }
    }
    {
        const TouchLayout layout(800,400,100,ConsoleProfile::MegaDrive,{});
        const auto right=layout.pad+QPointF(layout.unit,0);
        const auto fire=layout.buttons[0].center;
        const auto jump=layout.buttons[1].center;
        TouchFrame frame;
        auto put=[&](int i,int id,QPointF p) {
            frame.points[i*3]=float(id);
            frame.points[i*3+1]=float(p.x()*2);
            frame.points[i*3+2]=float(p.y()*2);
        };
        auto buttons=[&] {
            return frame.buttons(2.,[&](int,QPointF pos,bool){return layout.hit(pos,true);});
        };
        for (int i : {0,1}) {
            put(i,3,right);put(1-i,9,fire);
            frame.count=1;frame.changed=0;frame.action=TouchFrame::Down;
            check(buttons()==(i?2:128),"single touch");
            frame.count=2;frame.changed=1;frame.action=TouchFrame::PointerDown;
            check(buttons()==(128|2),"move and shoot in both orders");
            frame.action=TouchFrame::PointerUp;frame.changed=i;
            check(buttons()==2,"fire remains after lifting direction");
            frame.changed=1-i;
            check(buttons()==128,"direction remains after lifting fire");
            put(2,17,jump);
            frame.count=3;frame.action=TouchFrame::PointerDown;frame.changed=2;
            check(buttons()==(128|2|1),"three fingers");
            put(i,3,fire);frame.action=TouchFrame::Move;
            check(buttons()==3,"finger slid onto held button");
            frame.action=TouchFrame::PointerUp;frame.changed=i;
            check(buttons()==3,"shared button released too early");
            frame.action=TouchFrame::Cancel;
            check(!buttons(),"cancel clears buttons");
        }
        MenuGesture gesture;
        gesture.start({10,50});gesture.move({17,48});
        check(gesture.direction==MenuGesture::Pending,"tap jitter");
        gesture.move({12,35});gesture.move({120,25});
        check(gesture.direction==MenuGesture::Vertical&&!gesture.back({120,25}),"vertical drag changed axis");
        // Repeat swipes towards a clamped end. Neither the last tiny move
        // nor the synthetic release back towards the origin may reverse it.
        for(int sign : {-1,1})for(int i=0;i<12;++i){
            gesture.start({10,100});
            check(gesture.velocity==0,"previous fling leaked into swipe");
            const QPointF edge(10,100-sign*40);
            gesture.move(edge);
            const int pixels=gesture.scrollDelta(edge,false);
            check(pixels==40*sign,"wrong drag direction");
            gesture.sample(pixels,16,true);
            check(gesture.velocity*sign>0,"fling direction wrong");
            gesture.sample(pixels,16,false);
            check(gesture.velocity==0,"edge retained momentum");
            check(!gesture.scrollDelta(edge+QPointF(0,sign*4),false),"edge jitter reversed scroll");
            check(!gesture.scrollDelta({10,100},true),"lift reversed scroll");
        }
        gesture.start({100,20});gesture.move({60,20});
        gesture.sample(gesture.scrollDelta({60,20},false),16,true);
        check(!gesture.scrollDelta({64,20},false),"shelf jitter");
        const int reverse=gesture.scrollDelta({72,20},false);
        gesture.sample(reverse,16,true);
        check(reverse==-12&&gesture.velocity<0,"deliberate reversal kept old momentum");
        gesture.sample(-1,100,true);
        check(std::abs(gesture.velocity)<.2,"stale speed after pause");
        gesture.start({10,50});gesture.move({80,52});
        check(gesture.back({80,52})&&!gesture.back({44,52}),"back distance");
    }
    for (auto size : {QSize(640,320),QSize(820,380),QSize(1024,768),QSize(1900,900)}) {
        for (auto profile : {ConsoleProfile::MegaDrive, ConsoleProfile::MasterSystem,
                             ConsoleProfile::GameGear,ConsoleProfile::SG1000,ConsoleProfile::Pico}) {
            for(int scale : {65,80,100,120,140}) {
                TouchLayout layout(size.width(),size.height(),scale,profile,{});
                check(layout.menuHit({26,23}) && !layout.menuHit({80,30}),"corner");
                check(layout.hit(layout.pad,true)==0,"neutral");
                const auto diagonal=layout.hit(layout.pad+QPointF(.7,-.7)*layout.unit,true);
                check(diagonal==(16|128),"diagonal");
                for(bool six : {false,true}) {
                    unsigned bits=0;
                    for(const auto& key : layout.buttons) {
                        if(!layout.active(key.id,six)) continue;
                        const unsigned bit=1u<<key.id;
                        check(QRectF(QPointF(),size).contains(layout.bounds(key)),"button clipped");
                        check(layout.hit(key.center,six)==bit,"button obscured");
                        bits|=bit;
                    }
                    const unsigned expected=profile==ConsoleProfile::MegaDrive ? (six?0xf0f:0x10b) :
                        profile==ConsoleProfile::MasterSystem || profile==ConsoleProfile::GameGear ? 0x109 : 0x101;
                    check(bits==expected,"incorrect profile");
                }
            }
        }
    }
    for (auto type : {ControllerType::Menacer,ControllerType::LightPhaser,ControllerType::Justifier,ControllerType::Mouse})
        check(TouchPointer::buttonMask(TouchPointer::defaultButton(type))==2,"tap trigger/primary");
    for (auto type : {ControllerType::Pad,ControllerType::Paddle,ControllerType::SportsPad})
        check(!TouchPointer::buttonMask(TouchPointer::defaultButton(type)),"unwanted automatic button");
    check(TouchPointer::buttonMask(8)==256 && !TouchPointer::buttonMask(-1),"tap override");
    check(TouchPointer::relativeMotion({20,-10},{10,22,640,448})==QPointF(10,-5),"relative mouse motion");
    check(TouchPointer::paddle(-.5)==-32768 && TouchPointer::paddle(1)==32767,"paddle range");
    const TouchLayout picoMouse(800,400,100,ConsoleProfile::Pico,{},ControllerType::Mouse);
    check(picoMouse.active(1,false) && !picoMouse.directional(),"Pico auxiliary mouse");
    const unsigned masks[] = {0, 0x006, 0x10f, 0x00e, 0x10b, 0x001, 0x109};
    for (int i=1;i<=6;++i) {
        const auto device=ControllerType(i);
        const auto profile=(i==1 || i>=5) ? ConsoleProfile::MasterSystem : ConsoleProfile::MegaDrive;
        const TouchLayout layout(720,360,100,profile,{},device);
        check(!layout.directional() && !layout.hit(layout.pad+QPointF(30,0),true),"pointer area blocked");
        unsigned mask=0;
        for(const auto& key : layout.buttons) mask|=layout.hit(key.center,true);
        check(mask==masks[i],"incorrect peripheral buttons");
    }
    puts("Android touch layouts passed");
}
