#include "android/TouchLayout.h"
#include <cstdio>
#include <cstdlib>

static void check(bool valid,const char* why) {
    if(!valid) { std::fprintf(stderr,"%s\n",why); std::exit(1); }
}

int main() {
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
