#pragma once
#include "ControllerType.h"
#include "ControllerTopology.h"
#include "i18n/Localization.h"
#include <QVector>
#include <QString>
namespace ControllerChoices {
using Choice=QPair<QString,int>;
inline QVector<Choice> adapters(ConsoleProfile profile,bool jcart) {
    auto t=[](const char* s){return Localization::text(QString::fromUtf8(s));};
    QVector<Choice> result={{t("Нет адаптера"),0}};
    if(profile==ConsoleProfile::MegaDrive || profile==ConsoleProfile::MasterSystem){
        result.append({t("Team Player · порт 1"),1});result.append({t("Team Player · порт 2"),2});
        if(!jcart || profile==ConsoleProfile::MasterSystem)result.append({t("Team Player · оба порта"),3});
    }
    if(profile==ConsoleProfile::MegaDrive){
        result.append({QStringLiteral("4 Way Play"),4});
    }else if(profile==ConsoleProfile::MasterSystem){
        result.append({t("Master Tap · порт 1"),5});result.append({t("Master Tap · порт 2"),6});result.append({t("Master Tap · оба порта"),7});
    }
    return result;
}
inline QVector<Choice> devices(ConsoleProfile profile,int player,ControllerAdapter adapter,bool jcartPlayer){
    QVector<Choice> result={{Localization::text(QStringLiteral("Нет")),-1},{Localization::text(QStringLiteral("Геймпад")),0}};
    if(adapter!=ControllerAdapter::None||jcartPlayer)return result;
    if(profile==ConsoleProfile::MegaDrive&&player<2){
        if(player==0) result.append({QStringLiteral("HeartBeat Catalyst"),int(ControllerType::HeartBeat)});
        result.append({QStringLiteral("MD Mouse"),int(ControllerType::Mouse)});
        if(player==1){result.append({QStringLiteral("Menacer"),int(ControllerType::Menacer)});result.append({QStringLiteral("Justifier"),int(ControllerType::Justifier)});}
    }else if(profile==ConsoleProfile::MasterSystem&&player<2){
        result.append({QStringLiteral("Light Phaser"),int(ControllerType::LightPhaser)});
        result.append({QStringLiteral("SMS Paddle"),int(ControllerType::Paddle)});
        result.append({QStringLiteral("Sports Pad"),int(ControllerType::SportsPad)});
    }
    return result;
}
}
