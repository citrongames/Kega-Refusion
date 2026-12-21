#include "GamepadScripts.h"
#include "GamepadMenu.h"
#include "GamepadDialogs.h"
#include "LuaScriptsDialog.h"
#include "ScriptPanelManager.h"
#include "i18n/Localization.h"
#include <QAction>
#include <QFileInfo>
#include <QMap>
#include <QMenu>
#include <QPointer>
#include <QSet>
#include <QScopedValueRollback>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace {
QString loc(const char* s) { return Localization::text(QString::fromUtf8(s)); }
QString key(const ScriptUiWindow& w) { return QString::number(w.owner)+":"+QString::number(w.run)+":"+QString::number(w.handle); }
QString caption(const ScriptUiControl& c) { return c.text.isEmpty()?c.id:c.text; }
QAction* information(QMenu* menu,const QString& text) {
    auto* a=menu->addAction(text);a->setEnabled(false);a->setProperty("gamepadInformation",true);a->setProperty("gamepadLiteralText",true);return a;
}
}
struct GamepadScripts::Impl {
    GamepadScripts& owner;GamepadMenu& ui;LuaScriptsDialog& scripts;ScriptPanelManager& panels;
    QMenu *root,*windows,*journal;QAction *load,*empty,*noWindows;
    struct ScriptPage { QMenu* menu;QAction *run,*stop,*restart,*remove; };
    struct WindowPage { QMenu* menu;quint64 epoch=0;QVector<ScriptUiControl> structure;QVector<QAction*> controls;QMap<int,QMenu*> choices; };
    QMap<quint64,ScriptPage> scriptPages;
    QMap<QString,WindowPage> windowPages;
    bool queued=false,refreshing=false;
    QStringList displayedLog;

    Impl(GamepadScripts& o,GamepadMenu& u,LuaScriptsDialog& s,ScriptPanelManager& p):owner(o),ui(u),scripts(s),panels(p) {
        root=new QMenu(loc("Скрипты"),&ui);root->setObjectName("gamepadScripts");
        load=root->addAction(loc("Открыть скрипт…"));load->setObjectName("gamepadScriptOpen");load->setProperty("gamepadOpensDialog",true);
        empty=information(root,loc("Список пуст"));
        windows=root->addMenu(loc("Окна скриптов"));windows->setObjectName("gamepadScriptWindows");
        noWindows=information(windows,loc("Список пуст"));
        journal=root->addMenu(loc("Журнал скриптов"));journal->setObjectName("gamepadScriptLog");
        QObject::connect(load,&QAction::triggered,&owner,[this] {
            ui.chooseFile(loc("Открыть скрипт…"),scripts.scriptsDirectory(),{"lua"},[this](const QString& path){scripts.addScript(path,true);return true;});
        });
        QObject::connect(&scripts,&LuaScriptsDialog::scriptsChanged,&owner,[this]{schedule();});
        QObject::connect(&scripts,&LuaScriptsDialog::logChanged,&owner,[this]{schedule();});
        QObject::connect(&panels,&ScriptPanelManager::panelsChanged,&owner,[this]{schedule();});
        QObject::connect(&ui,&GamepadMenu::pageOpened,&owner,[this](QMenu* page){if(ours(page))refresh();});
    }
    // Menus belong to ui. Its QWidget teardown deletes them; do not call back
    // into GamepadMenu while its QObject children are being destroyed.
    bool ours(QObject* page) const { for(;page;page=page->parent())if(page==root)return true;return false; }
    void schedule() {
        if(queued || !ui.isVisible() || !ours(ui.activePage()))return;
        queued=true;QTimer::singleShot(0,&owner,[this]{queued=false;if(ui.isVisible()&&ours(ui.activePage()))refresh();});
    }
    void operate(quint64 id,LuaScriptsDialog::Operation op) {
        bool discard=false;
        if(op==LuaScriptsDialog::Operation::Remove)for(const auto& item:scripts.scriptViews())if(item.id==id&&item.dirty) {
            discard=GamepadDialogs::warning(&ui,loc("Скрипты"),loc("Убрать скрипт %1 и потерять несохранённые правки?").arg(item.name),
                QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Discard;
            if(!discard)return;
        }
        scripts.perform(id,op,discard);schedule();
    }
    void refreshScripts() {
        const auto entries=scripts.scriptViews();QSet<quint64> live;
        load->setEnabled(entries.size()<ScriptLimits::MaxScripts);empty->setVisible(entries.isEmpty());
        for(const auto& item:entries) {
            live.insert(item.id);
            if(!scriptPages.contains(item.id)) {
                auto* menu=new QMenu(item.name,root);root->insertMenu(windows->menuAction(),menu);
                menu->setObjectName("gamepadScript");menu->setProperty("scriptId",QVariant::fromValue(item.id));
                ScriptPage page{menu,menu->addAction(loc("Запустить скрипт")),menu->addAction(loc("Остановить")),
                    menu->addAction(loc("Перезапустить скрипт")),menu->addAction(loc("Убрать"))};
                page.run->setObjectName("gamepadScriptRun");page.stop->setObjectName("gamepadScriptStop");
                page.restart->setObjectName("gamepadScriptRestart");page.remove->setObjectName("gamepadScriptRemove");
                for(auto* a:{page.run,page.restart})QObject::connect(a,&QAction::triggered,&owner,[this,id=item.id]{operate(id,LuaScriptsDialog::Operation::Run);});
                QObject::connect(page.stop,&QAction::triggered,&owner,[this,id=item.id]{operate(id,LuaScriptsDialog::Operation::Stop);});
                QObject::connect(page.remove,&QAction::triggered,&owner,[this,id=item.id]{operate(id,LuaScriptsDialog::Operation::Remove);});
                scriptPages.insert(item.id,page);
            }
            const auto& page=scriptPages[item.id];page.menu->setTitle(item.name+" · "+item.status);page.menu->menuAction()->setProperty("gamepadLiteralText",true);
            ui.setActionHint(page.menu->menuAction(),item.path);
            page.run->setEnabled(item.canRun);page.stop->setEnabled(item.canStop);page.restart->setEnabled(item.canRestart);page.remove->setEnabled(item.canRemove);
        }
        for(auto it=scriptPages.begin();it!=scriptPages.end();) {
            if(!live.contains(it.key())){ui.dismissPage(it->menu);delete it->menu;it=scriptPages.erase(it);}else ++it;
        }
    }
    ScriptUiEvent event(const ScriptUiWindow& w,quint64 epoch,const QString& id,ScriptUiEventKind kind,const QVariant& value={}) {
        return {w.owner,w.run,w.handle,0,epoch,id,kind,value};
    }
    void send(const ScriptUiEvent& e) { panels.activateControl(e);schedule(); }
    bool current(const ScriptUiEvent& e,ScriptUiControl& control) const {
        const auto snapshot=panels.controlsSnapshot();if(snapshot.epoch!=e.epoch)return false;
        for(const auto& w:snapshot.windows)if(w.owner==e.owner&&w.run==e.run&&w.handle==e.window)
            for(const auto& c:w.controls)if(c.id==e.control){control=c;return c.enabled;}
        return false;
    }
    void build(WindowPage& page,const ScriptUiWindow& w,quint64 epoch) {
        // Structure/epoch changes invalidate input dialogs and captured callbacks.
        for(auto* sub:page.choices){ui.dismissPage(sub);delete sub;}
        page.choices.clear();page.menu->clear();page.controls.clear();page.structure=w.controls;page.epoch=epoch;
        for(int i=0;i<w.controls.size();++i) {
            const auto& c=w.controls[i];QAction* a=nullptr;
            if(c.kind==ScriptUiKind::Row||c.kind==ScriptUiKind::Graph){page.controls.append(nullptr);continue;}
            if(c.kind==ScriptUiKind::Label||c.kind==ScriptUiKind::Group)a=information(page.menu,caption(c));
            else if(c.kind==ScriptUiKind::Select) {
                auto* choices=page.menu->addMenu(caption(c));page.choices.insert(i,choices);a=choices->menuAction();
            }else {
                a=page.menu->addAction(caption(c));
                if(c.kind==ScriptUiKind::Checkbox)a->setCheckable(true);
                if(c.kind==ScriptUiKind::Number)a->setProperty("gamepadAdjustable",true);
                if(c.kind==ScriptUiKind::Text)a->setProperty("gamepadOpensDialog",true);
                auto e=event(w,epoch,c.id,c.kind==ScriptUiKind::Button?ScriptUiEventKind::Click:ScriptUiEventKind::Change);
                QObject::connect(a,&QAction::triggered,&owner,[this,e,kind=c.kind](bool checked) mutable {
                    ScriptUiControl c;if(!current(e,c)||c.kind!=kind)return;
                    if(kind==ScriptUiKind::Text) {
                        const auto value=ui.inputDialog(caption(c),c.value.toString(),3);
                        if(value.isNull())return;
                        if(value.toUtf8().size()>ScriptUiLimits::MaxTextBytes){GamepadDialogs::warning(&ui,loc("Скрипты"),loc("Текст слишком длинный."));return;}
                        e.value=value;
                    }else if(kind==ScriptUiKind::Number)e.value=std::clamp(c.value.toDouble()+c.step,c.minimum,c.maximum);
                    else if(kind==ScriptUiKind::Checkbox)e.value=checked;
                    send(e);
                });
#ifdef Q_OS_ANDROID
                if(c.kind==ScriptUiKind::Number)QObject::connect(&ui,&GamepadMenu::touchValueChanged,a,[this,a,e](QAction* selected,double value) mutable {
                    ScriptUiControl c;
                    if(selected!=a || !current(e,c) || c.kind!=ScriptUiKind::Number)return;
                    e.value=std::clamp(value,c.minimum,c.maximum);send(e);
                });
#endif
                if(c.kind==ScriptUiKind::Number)QObject::connect(&ui,&GamepadMenu::adjusted,a,[this,a,e](QAction* selected,int direction) mutable {
                    if(selected!=a)return;
                    ScriptUiControl c;if(!current(e,c)||c.kind!=ScriptUiKind::Number)return;
                    e.value=std::clamp(c.value.toDouble()+direction*c.step,c.minimum,c.maximum);send(e);
                });
            }
            a->setProperty("gamepadLiteralText",true);a->setProperty("scriptControl",c.id);page.controls.append(a);
        }
    }
    void refreshWindows() {
        const auto snapshot=panels.controlsSnapshot();QSet<QString> live;noWindows->setVisible(snapshot.windows.isEmpty());
        for(const auto& w:snapshot.windows) {
            const auto id=key(w);live.insert(id);
            if(!windowPages.contains(id)) {
                auto* menu=windows->addMenu(w.title);menu->setObjectName("gamepadScriptWindow");
                menu->setProperty("scriptWindow",id);WindowPage page;page.menu=menu;windowPages.insert(id,std::move(page));
            }
            auto& page=windowPages[id];page.menu->setTitle(w.title);page.menu->menuAction()->setProperty("gamepadLiteralText",true);
            bool rebuild=page.epoch!=snapshot.epoch||page.structure.size()!=w.controls.size();
            if(!rebuild)for(int i=0;i<w.controls.size();++i)if(page.structure[i].id!=w.controls[i].id||page.structure[i].kind!=w.controls[i].kind||page.structure[i].parent!=w.controls[i].parent){rebuild=true;break;}
            if(rebuild||page.menu->actions().isEmpty())build(page,w,snapshot.epoch);
            for(int i=0;i<w.controls.size();++i) {
                const auto& c=w.controls[i];auto* a=page.controls[i];if(!a)continue;
                if(c.kind==ScriptUiKind::Number)ui.setTouchRange(a,c.value.toDouble(),c.minimum,c.maximum,c.step,caption(c),c.value.toString());
                QString title=caption(c);
                if(c.kind==ScriptUiKind::Text||c.kind==ScriptUiKind::Number)title+=" · "+c.value.toString();
                if(c.kind==ScriptUiKind::Select)title+=" · "+c.items.value(c.value.toInt()-1);
                a->setText(title);
                const bool information=c.kind==ScriptUiKind::Label||c.kind==ScriptUiKind::Group;
                a->setEnabled(c.enabled&&!information);
                if(information)ui.setActionHint(a,c.text);
                if(c.kind==ScriptUiKind::Checkbox)a->setChecked(c.value.toBool());
                if(c.kind==ScriptUiKind::Select) {
                    auto* sub=page.choices[i];
                    if(sub->property("scriptItems").toStringList()!=c.items) {
                        sub->clear();sub->setProperty("scriptItems",c.items);
                        for(int n=0;n<c.items.size();++n) {
                            auto* choice=sub->addAction(c.items[n]);choice->setProperty("gamepadLiteralText",true);choice->setCheckable(true);
                            const auto e=event(w,snapshot.epoch,c.id,ScriptUiEventKind::Change,n+1);
                            QObject::connect(choice,&QAction::triggered,&owner,[this,e,items=c.items,sub]{
                                ScriptUiControl c;if(current(e,c)&&c.items==items)send(e);
                                ui.dismissPage(sub);
                            });
                        }
                    }
                    for(int n=0;n<sub->actions().size();++n)sub->actions()[n]->setChecked(n==c.value.toInt()-1);
                }
            }
        }
        for(auto it=windowPages.begin();it!=windowPages.end();) {
            if(!live.contains(it.key())){ui.dismissPage(it->menu);delete it->menu;it=windowPages.erase(it);}else ++it;
        }
    }
    void refreshLog() {
        if(ui.activePage()!=journal)return;
        const auto log=scripts.logMessages();if(log==displayedLog&&!journal->actions().isEmpty())return;
        displayedLog=log;journal->clear();
        auto* clear=journal->addAction(loc("Очистить журнал"));QObject::connect(clear,&QAction::triggered,&scripts,&LuaScriptsDialog::clearLog);
        if(log.isEmpty())information(journal,loc("Список пуст"));
        for(auto it=log.crbegin();it!=log.crend();++it){auto* a=information(journal,*it);ui.setActionHint(a,*it);}
    }
    void refresh() { if(refreshing)return;const QScopedValueRollback<bool> guard(refreshing,true);refreshScripts();refreshWindows();refreshLog(); }
};
GamepadScripts::GamepadScripts(GamepadMenu& ui,LuaScriptsDialog& scripts,ScriptPanelManager& panels):QObject(&ui),d(std::make_unique<Impl>(*this,ui,scripts,panels)){}
GamepadScripts::~GamepadScripts()=default;
void GamepadScripts::open() { d->refresh();d->ui.openPage(d->root); }
