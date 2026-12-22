#include "NetplayTimeline.h"
#include "core/LibretroHost.h"
#include <QtEndian>
#include <QJsonArray>
#include <cstring>
#include "input/ControllerType.h"
namespace {
void append64(QByteArray& b,quint64 n) { n=qToBigEndian(n); b.append(reinterpret_cast<const char*>(&n),8); }
quint16 neutral(quint16 b) {
    if ((b & 0x30)==0x30) b &= ~0x30; // libretro UP/DOWN
    if ((b & 0xc0)==0xc0) b &= ~0xc0; // LEFT/RIGHT
    return b;
}

}
QByteArray NetplayTimeline::inputBytes(const MovieInput& in) {
    QByteArray b; b.reserve(in.pico[0]?72:40);
    for (unsigned i=0;i<MaxControllerPlayers;++i) {
        const auto n=qToBigEndian(in.buttons[i]); b.append(reinterpret_cast<const char*>(&n),2);
    }
    for (unsigned i=0;i<MaxGunPlayers;++i) append64(b,in.aim[i]);
    if(in.pico[0])b.append(reinterpret_cast<const char*>(in.pico.data()),in.pico.size());
    return b;
}
bool NetplayTimeline::parseInput(const QByteArray& b,MovieInput& in) {
    if (b.size()!=40 && b.size()!=72) return false;
    MovieInput parsed;
    for (unsigned i=0;i<MaxControllerPlayers;++i)
        parsed.buttons[i]=qFromBigEndian<quint16>(b.constData()+2*i);
    for (unsigned i=0;i<MaxGunPlayers;++i) {
        parsed.aim[i]=qFromBigEndian<quint64>(b.constData()+16+8*i);
        if (parsed.aim[i]>>33) return false;
    }
    if(b.size()==72) {
        std::memcpy(parsed.pico.data(),b.constData()+40,32);
        if(!parsed.pico[0] || !validAccessory(parsed.pico.data()))return false;
    }
    in=parsed; return true;
}
QByteArray NetplayTimeline::frameBytes(quint64 epoch,quint64 frame,const MovieInput& in,const QByteArray& digest) {
    QByteArray b; append64(b,epoch); append64(b,frame); b+=inputBytes(in);
    if (digest.size()==32) b+=digest;
    return b;
}
unsigned NetplayTimeline::localInputSource(int role,const QJsonObject& configuration) {
    if(role<1 || role>int(MaxGunPlayers) ||
       configuration.value("adapter").toInt(-1)!=int(ControllerAdapter::None))return 0;
    const auto controllers=configuration.value("controllers").toArray();
    const unsigned target=unsigned(role-1);
    if(target>=unsigned(controllers.size()))return 0;
    const int kind=controllers[int(target)].toObject().value("kind").toInt(-1);
    if(kind<=int(ControllerType::Pad) || kind>int(ControllerType::SportsPad))return 0;
    for(unsigned source=0;source<MaxGunPlayers && source<unsigned(controllers.size());++source) {
        const auto device=controllers[int(source)].toObject();
        if(device.value("connected").toBool() && device.value("kind").toInt(-1)==kind)return source;
    }
    return target;
}
MovieInput NetplayTimeline::merge(const QList<QPair<int,MovieInput>>& inputs,unsigned relativeRolesMask) {
    MovieInput result; result.aim.fill(quint64(1)<<32);
    std::array<int,MaxGunPlayers> relativeX{},relativeY{};
    unsigned picoDirections=0,picoRed=0;
    for (const auto& p:inputs) {
        if (p.first<1 || p.first>int(MaxControllerPlayers)) continue;
        const int port=p.first-1;
        // Role 1 owns the Pico pen, page and accessories. Stable peer order wins
        // if a host intentionally assigns this role to multiple participants.
        if(port==0 && p.second.pico[0]==ScKeyboard::Tag) {
            if(result.pico[0]!=ScKeyboard::Tag)result.pico={};
            result.pico[0]=ScKeyboard::Tag;
            for(unsigned i=1;i<=ScKeyboard::Bytes;++i)result.pico[i]|=p.second.pico[i];
        } else if(port==0 && p.second.pico[0]==1) {
            result.pico=p.second.pico;
            picoDirections|=p.second.pico[3];picoRed|=p.second.pico[2]&8;
        }
        // Each participant's selected local device is encoded into input slot zero.
        result.buttons[port] |= p.second.buttons[0];
        if (port>=int(MaxGunPlayers)) continue;
        if (relativeRolesMask & (1u<<port)) {
            relativeX[port]+=qint16(p.second.aim[0]);
            relativeY[port]+=qint16(p.second.aim[0]>>16);
        } else if (!(p.second.aim[0]&(quint64(1)<<32))) {
            // Stable peer-id order resolves simultaneous absolute aiming.
            result.aim[port]=p.second.aim[0];
        }
    }
    for (unsigned port=0;port<MaxGunPlayers;++port) if(relativeRolesMask & (1u<<port)) {
        const auto x=quint16(qint16(qBound(-255,relativeX[port],255)));
        const auto y=quint16(qint16(qBound(-255,relativeY[port],255)));
        result.aim[port]=x | (quint64(y)<<16);
    }
    for (auto& b:result.buttons) b=neutral(b);
    if(result.pico[0]==1) {
        result.pico[3]=uint8_t(neutral(quint16(picoDirections<<4))>>4);
        result.pico[2]=uint8_t((result.pico[2]&~8)|picoRed);
    }
    return result;
}
void NetplayTimeline::apply(LibretroHost& h,const MovieInput& in) {
    h.setAccessoryInput(in.pico);
    for (unsigned p=0;p<MaxControllerPlayers;++p) h.setButtons(p,in.buttons[p]);
    for (unsigned p=0;p<MaxGunPlayers;++p) {
        const int x=qint16(in.aim[p]),y=qint16(in.aim[p]>>16);
        const auto kind=h.controllerKind(p);
        if(isAnalogController(kind)) h.setPointer(p,x,y);
        else h.setGunAim(p,x,y,bool(in.aim[p]&(quint64(1)<<32)));
    }
}
