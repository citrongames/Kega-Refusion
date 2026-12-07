#pragma once
#include "InputManager.h"
#include "i18n/Localization.h"
namespace BindingEditor {
inline const QVector<int> commands = {
    PauseCommand, FastForwardCommand, SaveCommand, LoadCommand,
    ResetCommand, FullscreenCommand, MuteCommand,
    NextSlotCommand, PreviousSlotCommand, MenuCommand, RewindCommand, HardResetCommand,
    FrameAdvanceCommand, FrameBackCommand,
    SpeedDecreaseCommand, SpeedIncreaseCommand, SpeedResetCommand,
    SaveFileCommand, LoadFileCommand, ScreenshotCommand
};

inline QString commandName(int command) {
    switch (command) {
    case PauseCommand: return Localization::text(QStringLiteral("Пауза"));
    case FastForwardCommand: return Localization::text(QStringLiteral("Ускорение (удерживать)"));
    case SaveCommand: return Localization::text(QStringLiteral("Быстрое сохранение"));
    case LoadCommand: return Localization::text(QStringLiteral("Быстрая загрузка"));
    case ResetCommand: return Localization::text(QStringLiteral("Сброс"));
    case HardResetCommand: return Localization::text(QStringLiteral("Перезапуск питания"));
    case FrameAdvanceCommand: return Localization::text(QStringLiteral("Следующий кадр"));
    case FrameBackCommand: return Localization::text(QStringLiteral("Предыдущий кадр"));
    case SpeedDecreaseCommand: return Localization::text(QStringLiteral("Замедлить на 5%"));
    case SpeedIncreaseCommand: return Localization::text(QStringLiteral("Ускорить на 5%"));
    case SpeedResetCommand: return Localization::text(QStringLiteral("Вернуть 100%"));
    case FullscreenCommand: return Localization::text(QStringLiteral("Полный экран"));
    case MuteCommand: return Localization::text(QStringLiteral("Без звука"));
    case NextSlotCommand: return Localization::text(QStringLiteral("Следующий слот"));
    case PreviousSlotCommand: return Localization::text(QStringLiteral("Предыдущий слот"));
    case MenuCommand: return Localization::text(QStringLiteral("Меню"));
    case RewindCommand: return Localization::text(QStringLiteral("Перемотка назад (удерживать)"));
    case SaveFileCommand: return Localization::text(QStringLiteral("Сохранить в файл"));
    case LoadFileCommand: return Localization::text(QStringLiteral("Загрузить из файла"));
    case ScreenshotCommand: return Localization::text(QStringLiteral("Сохранить скриншот"));
    default: return QString();
    }
}

inline QVector<PadBinding> updatedPads(const PadBinding& first, const PadBinding& second,
                              const PadBinding& binding, bool replace) {
    if (replace) return {binding, PadBinding{}};
    if (first == binding || second == binding) return {first, second};
    if (first.kind == PadBinding::None)
        return second.kind == PadBinding::None ? QVector<PadBinding>{binding, PadBinding{}}
                                               : QVector<PadBinding>{second, binding};
    return second.kind == PadBinding::None ? QVector<PadBinding>{first, binding}
                                           : QVector<PadBinding>{second, binding};
}

// Shared by desktop drafts and the couch editor. Only the supplied drafts change.
inline QSet<int> assignPad(InputManager& input,ConsoleProfile profile,int player,int target,
                          const QString& deviceKey,const QVector<QString>& devices,
                          const QVector<QVector<int>>& gameTargets,QVector<PlayerMapping>& mappings,
                          const PadBinding& binding,bool replace=false){
    QSet<int> changed;
    auto& selected=mappings[player];
    const bool duplicate=input.capturedBindingConflicts(profile,deviceKey,target,selected.padBinding(target,0),binding)||
        input.capturedBindingConflicts(profile,deviceKey,target,selected.padBinding(target,1),binding);
    if(!replace&&duplicate){
        for(int slot=0;slot<2;++slot){const auto configured=selected.padBinding(target,slot);
            if(configured.kind==PadBinding::Automatic&&input.capturedBindingConflicts(profile,deviceKey,target,configured,binding)){
                selected.setPadBinding(target,slot,binding);changed.insert(player);
            }
        }
        return changed;
    }
    for(int otherPlayer=0;otherPlayer<mappings.size();++otherPlayer){
        if(devices.value(otherPlayer)!=deviceKey)continue;
        auto& mapping=mappings[otherPlayer];QSet<int> targets;
        for(auto it=mapping.pad.cbegin();it!=mapping.pad.cend();++it)targets.insert(it.key());
        for(auto it=mapping.padSecondary.cbegin();it!=mapping.padSecondary.cend();++it)targets.insert(it.key());
        for(int other:targets){
            if(otherPlayer==player&&other==target)continue;
            if(other<16&&!gameTargets.value(otherPlayer).contains(other))continue;
            if(otherPlayer!=player&&target<16&&other<16)continue;
            PadBinding first=mapping.padBinding(other,0),second=mapping.padBinding(other,1);bool removed=false;
            for(auto* configured:{&first,&second})if(input.capturedBindingConflicts(profile,deviceKey,other,*configured,binding)){
                *configured={};removed=true;
            }
            if(removed){if(first.kind==PadBinding::None){first=second;second={};}
                mapping.setPadBinding(other,0,first);mapping.setPadBinding(other,1,second);changed.insert(otherPlayer);
            }
        }
    }
    const auto first=target==MenuCommand&&selected.padBinding(target,0).kind==PadBinding::Automatic?PadBinding{}:selected.padBinding(target,0);
    const auto alternatives=updatedPads(first,selected.padBinding(target,1),binding,replace);
    selected.setPadBinding(target,0,alternatives[0]);selected.setPadBinding(target,1,alternatives[1]);changed.insert(player);
    return changed;
}
}
