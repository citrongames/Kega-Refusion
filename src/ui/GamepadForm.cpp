#include "GamepadForm.h"
#include "GamepadMenu.h"
#include "PacksSettingsPage.h"
#include "i18n/Localization.h"
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractItemModel>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QPixmap>
#include <QIcon>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableView>
#include <QTimer>
#include <functional>
#include <memory>
namespace {
QString loc(const char* s){return Localization::text(QString::fromUtf8(s));}
class Presenter : public QObject {
public:
    GamepadMenu& ui; QDialog& dialog; QMenu root;
    QVector<std::function<void()>> updates;
    bool compactSettings=false;
    Presenter(GamepadMenu& u,QDialog& d):ui(u),dialog(d),root(d.windowTitle()){}
    void refresh(){for(const auto& update:updates)update();ui.update();}
    void field(QMenu* menu,QWidget* widget,QString name={}) {
        if(!widget)return;
        if(auto* packs=qobject_cast<PacksSettingsPage*>(widget)){packs->bindGamepad(*menu,ui);return;}
        if(auto* buttons=qobject_cast<QDialogButtonBox*>(widget);buttons&&root.property("gamepadRichList").toBool()&&buttons->standardButtons()==QDialogButtonBox::Close)return;
        if(auto* scroll=qobject_cast<QScrollArea*>(widget)){field(menu,scroll->widget(),name);return;}
        if(auto* group=qobject_cast<QGroupBox*>(widget)){
            auto* sub=menu->addMenu(group->title());layout(sub,group->layout());return;
        }
        if(auto* list=qobject_cast<QListWidget*>(widget)){
            const QString title=name.isEmpty()?list->accessibleName():name;
            auto* sub=menu->addMenu(title);sub->setObjectName(list->objectName());
            updates.push_back([sub,list,title]{sub->setTitle(list->currentItem()?title+" "+list->currentItem()->text():title);});
            connect(&ui,&GamepadMenu::pageOpened,sub,[this,sub,list](QMenu* page){if(page!=sub)return;sub->clear();
                for(int i=0;i<list->count();++i){auto* a=sub->addAction(list->item(i)->text());const auto id=list->item(i)->data(Qt::UserRole);
                    connect(a,&QAction::triggered,this,[this,list,sub,id]{
                        for(int n=0;n<list->count();++n)if(list->item(n)->data(Qt::UserRole)==id){list->setCurrentRow(n);break;}
                        refresh();ui.dismissPage(sub);
                    });
                }
                if(!list->count()){auto* empty=sub->addAction(loc("Список пуст"));empty->setEnabled(false);}
            });return;
        }
        if(auto* table=qobject_cast<QTableView*>(widget)){tablePage(menu,table);return;}
        if(auto* label=qobject_cast<QLabel*>(widget)){
            if(label->property("gamepadHelp").toBool()){
                QPointer<QAction> target=menu->actions().value(menu->actions().size()-1);
                updates.push_back([target,menu,label]{const auto hint=label->toolTip().isEmpty()?label->text():label->toolTip();if(target)target->setProperty("gamepadHint",hint);else menu->setProperty("gamepadHint",hint);});return;
            }
            // Static explanatory prose belongs to the field hint, not another selectable row.
            if((label->property("gamepadHelp").toBool()||(compactSettings&&name.isEmpty())||root.property("gamepadRichList").toBool())&&!label->text().isEmpty()&&!label->isHidden()&&
               (label->property("gamepadHelp").toBool()||!label->objectName().contains("Status",Qt::CaseInsensitive))){
                if(!menu->actions().isEmpty())menu->actions().last()->setProperty("gamepadHint",label->text());else menu->setProperty("gamepadHint",label->text());
                return;
            }
            auto* action=menu->addAction(QString());action->setEnabled(false);action->setProperty("gamepadInformation",true);
            updates.push_back([action,label,name]{action->setVisible(!label->isHidden()&&!label->text().isEmpty());action->setText(name.isEmpty()?label->text():name+" "+label->text());action->setProperty("gamepadHint",label->text());});return;
        }
        if(auto* button=qobject_cast<QAbstractButton*>(widget)) {
            const auto own=button->text().isEmpty()?button->accessibleName():button->text();
            if(!own.isEmpty())name=own;
            if(name.isEmpty())name=button->toolTip();
            auto* action=menu->addAction(name);action->setObjectName(button->objectName());action->setCheckable(button->isCheckable());
            updates.push_back([action,button,name]{action->setText(button->text().isEmpty()?name:button->text());action->setVisible(!button->isHidden());action->setEnabled(button->isEnabled());if(action->isCheckable())action->setChecked(button->isChecked());});
            connect(action,&QAction::triggered,this,[this,button]{button->click();refresh();});return;
        }
        if(auto* combo=qobject_cast<QComboBox*>(widget)) {
            auto* sub=menu->addMenu(name);auto* action=sub->menuAction();
            updates.push_back([action,combo,name]{action->setText(name+" "+combo->currentText());action->setEnabled(combo->isEnabled());});
            connect(&ui,&GamepadMenu::pageOpened,sub,[this,sub,combo](QMenu* page){if(page!=sub)return;sub->clear();
                for(int i=0;i<combo->count();++i){auto* a=sub->addAction(combo->itemText(i));a->setCheckable(true);a->setChecked(i==combo->currentIndex());a->setEnabled(combo->model()->flags(combo->model()->index(i,0))&Qt::ItemIsEnabled);
                    connect(a,&QAction::triggered,this,[this,combo,i,sub]{combo->setCurrentIndex(i);emit combo->activated(i);refresh();ui.dismissPage(sub);});}
            });return;
        }
        if(auto* line=qobject_cast<QLineEdit*>(widget)) {
            auto* action=menu->addAction(name);action->setObjectName(widget->objectName());action->setProperty("gamepadOpensDialog",true);
            updates.push_back([action,line,name]{action->setText(name+" "+(line->echoMode()==QLineEdit::Normal?line->text():QString(line->text().size(),QChar(0x2022))));action->setEnabled(line->isEnabled()&&!line->isReadOnly());});
            connect(action,&QAction::triggered,this,[this,line,name]{auto text=ui.inputDialog(name,line->text(),3,{},line->echoMode()!=QLineEdit::Normal);if(!text.isNull())line->setText(text);refresh();});return;
        }
        std::function<void(int)> adjust;std::function<QString()> value;
        if(auto* spin=qobject_cast<QSpinBox*>(widget)){adjust=[spin](int d){spin->stepBy(d);};value=[spin]{return spin->text();};}
        else if(auto* spin=qobject_cast<QDoubleSpinBox*>(widget)){adjust=[spin](int d){spin->stepBy(d);};value=[spin]{return spin->text();};}
        else if(auto* slider=qobject_cast<QSlider*>(widget)){adjust=[slider](int d){slider->setValue(slider->value()+d*slider->singleStep());};value=[slider]{return QString::number(slider->value());};}
        if(adjust){auto* action=menu->addAction(name);action->setObjectName(widget->objectName());action->setProperty("gamepadAdjustable",true);
            updates.push_back([action,widget,name,value]{action->setText(name+" "+value());action->setEnabled(widget->isEnabled());});
#ifdef Q_OS_ANDROID
            auto range=[this,action,name,value](auto* field) {
                if(!field || field->property("gamepadDirectEntry").toBool())return;
                updates.push_back([this,action,field,name,value]{
                    const auto title=name.endsWith(':')?name.chopped(1):name;
                    const auto display=field->objectName()=="settingsMasterVolumeSlider"?value()+"%":value();
                    ui.setTouchRange(action,field->value(),field->minimum(),field->maximum(),field->singleStep(),title,display);
                });
                connect(&ui,&GamepadMenu::touchValueChanged,action,[this,action,field](QAction* selected,double next){
                    if(action==selected){field->setValue(next);refresh();}
                });
            };
            range(qobject_cast<QSpinBox*>(widget));
            range(qobject_cast<QDoubleSpinBox*>(widget));
            range(qobject_cast<QSlider*>(widget));
#endif
            connect(action,&QAction::triggered,this,[this,widget,name,adjust]{
                if(auto* spin=qobject_cast<QSpinBox*>(widget);spin&&spin->property("gamepadDirectEntry").toBool()){
                    const auto text=ui.inputDialog(name,QString::number(spin->value()),3);bool ok=false;const int value=text.toInt(&ok);
                    if(ok&&value>=spin->minimum()&&value<=spin->maximum())spin->setValue(value);
                }else adjust(1);refresh();});
            connect(&ui,&GamepadMenu::adjusted,action,[this,action,adjust](QAction* selected,int d){if(selected==action){adjust(d);refresh();}});return;
        }
        if(widget->layout()&&!name.isEmpty()){auto* sub=menu->addMenu(name);layout(sub,widget->layout());}
        else layout(menu,widget->layout(),name);
    }
    void layout(QMenu* menu,QLayout* box,const QString& name={}) {
        if(!box)return;
        if(auto* form=qobject_cast<QFormLayout*>(box)){
            for(int i=0;i<form->rowCount();++i){auto* l=form->itemAt(i,QFormLayout::LabelRole);auto* f=form->itemAt(i,QFormLayout::FieldRole);
                auto* label=l?qobject_cast<QLabel*>(l->widget()):nullptr;QString title=label?label->text():name;
                if(l&&l->widget()&&!label)field(menu,l->widget(),name);
                if(f){if(f->widget())field(menu,f->widget(),title);else layout(menu,f->layout(),title);}
                else if(auto* item=form->itemAt(i,QFormLayout::SpanningRole)){if(item->widget())field(menu,item->widget(),title);else layout(menu,item->layout(),title);}
            }return;
        }
        bool sliderRow=false;
        for(int i=0;i<box->count();++i)sliderRow|=qobject_cast<QSlider*>(box->itemAt(i)->widget())!=nullptr;
        for(int i=0;i<box->count();++i){auto* item=box->itemAt(i);
            if(compactSettings&&sliderRow&&qobject_cast<QLabel*>(item->widget()))continue;
            if(item->widget())field(menu,item->widget(),name);else layout(menu,item->layout(),name);
        }
    }
    void tablePage(QMenu* list,QTableView* table) {
        const bool achievements=table->objectName()==QStringLiteral("achievementsTable");
        const bool cheats=table->objectName()==QStringLiteral("cheatsTable");
        list->setProperty("gamepadRichList",true);
        struct Row { QPointer<QAction> action; QPersistentModelIndex index; };
        struct Page { bool pending=false, badgesPending=false; QVector<QPointer<QMenu>> menus; QVector<QPointer<QAction>> actions; QVector<Row> rows; };
        auto state=std::make_shared<Page>();
        auto update=[this,table,state,achievements,cheats](int first=0,int last=2147483647){
            auto* model=table->model();
            for(const auto& row:state->rows){if(!row.action||!row.index.isValid())continue;
                const int n=row.index.row();if(n<first||n>last)continue;auto* a=row.action.data();
                auto data=[&](int col,int role=Qt::DisplayRole){return model->index(n,col).data(role);};
                if(achievements){
                    const QString title=data(1).toString().section('\n',0,0);
                    const QString status=data(4,Qt::UserRole).toBool()?loc("Открыто: хардкор"):
                        data(3,Qt::UserRole).toBool()?loc("Открыто: софткор"):loc("Не открыто");
                    a->setText(title);
                    a->setProperty("gamepadSubtitle",status+" · "+loc("%1 очков").arg(data(2).toInt())+" · "+data(1).toString().section('\n',1));
                    const auto badge=data(0,Qt::DecorationRole);
                    a->setIcon(QIcon(qvariant_cast<QPixmap>(badge)));
                    a->setProperty("gamepadHint",data(1,Qt::ToolTipRole).toString());
                }else if(cheats){
                    const QString code=data(1).toString(),name=data(2).toString();
                    a->setText(name.isEmpty()?code:name);
                    a->setChecked(data(0,Qt::CheckStateRole).toInt()==Qt::Checked);
                    a->setProperty("gamepadSubtitle",(a->isChecked()?loc("Включён"):loc("Выключен"))+" · "+code);
#ifdef Q_OS_ANDROID
                    a->setProperty("gamepadHint",loc("Касание — включить или выключить, стрелка — изменить"));
#else
                    a->setProperty("gamepadHint",loc("Подтверждение — включить/выключить; вправо — изменить"));
#endif
                }
            }
            ui.update();
        };
        if(achievements){
            auto* sorting=list->addMenu(loc("Сортировка"));sorting->menuAction()->setProperty("gamepadListHeader",true);
            list->insertAction(list->actions().first(),sorting->menuAction());
            connect(&ui,&GamepadMenu::pageOpened,sorting,[this,table,sorting](QMenu* page){
                if(page!=sorting)return;
                sorting->clear();
                auto* original=sorting->addAction(loc("Исходный порядок"));
                connect(original,&QAction::triggered,this,[this,table,sorting]{table->sortByColumn(-1,Qt::AscendingOrder);ui.dismissPage(sorting);});
                for(int col=1;col<table->model()->columnCount();++col){
                    const auto label=table->model()->headerData(col,Qt::Horizontal).toString();
                    for(auto order:{Qt::AscendingOrder,Qt::DescendingOrder}){
                        auto* a=sorting->addAction(label+" · "+(order==Qt::AscendingOrder?loc("По возрастанию"):loc("По убыванию")));
                        a->setProperty("gamepadSortColumn",col);a->setProperty("gamepadSortOrder",int(order));
                        a->setCheckable(true);a->setChecked(table->horizontalHeader()->sortIndicatorSection()==col&&table->horizontalHeader()->sortIndicatorOrder()==order);
                        connect(a,&QAction::triggered,this,[this,table,sorting,col,order]{table->sortByColumn(col,order);ui.dismissPage(sorting);});
                    }
                }
            });
        }
        auto* detail=new QMenu(list);
        connect(&ui,&GamepadMenu::pageOpened,detail,[this,detail,table](QMenu* page){
                    const auto anchor=detail->property("gamepadModelIndex").value<QPersistentModelIndex>();
                    if(page!=detail||!anchor.isValid())return;
                    qDeleteAll(detail->findChildren<QMenu*>(QString(),Qt::FindDirectChildrenOnly));detail->clear();
                    auto* model=table->model();table->selectRow(anchor.row());
                    for(int col=0;col<model->columnCount();++col){
                        QPersistentModelIndex index(model->index(anchor.row(),col));const auto flags=model->flags(index);
                        const QString heading=model->headerData(col,Qt::Horizontal).toString();
                        QString display=index.data().toString();if(display.isEmpty())display=index.data(Qt::AccessibleTextRole).toString();
                        if(heading.isEmpty()&&display.isEmpty()&&!(flags&(Qt::ItemIsEditable|Qt::ItemIsUserCheckable)))continue;
                        auto* a=detail->addAction(heading+" "+display);
                        if(flags&Qt::ItemIsUserCheckable){a->setCheckable(true);a->setChecked(index.data(Qt::CheckStateRole).toInt()==Qt::Checked);connect(a,&QAction::triggered,this,[this,index,model,detail](bool checked){if(index.isValid())model->setData(index,checked?Qt::Checked:Qt::Unchecked,Qt::CheckStateRole);refresh();ui.dismissPage(detail);});}
                        else if(flags&Qt::ItemIsEditable)connect(a,&QAction::triggered,this,[this,index,model,heading,a]{if(!index.isValid())return;auto text=ui.inputDialog(heading,index.data().toString(),3);if(!text.isNull())model->setData(index,text);a->setText(heading+" "+index.data().toString());refresh();});
                        else {
                            const QString body=index.data(Qt::ToolTipRole).toString().isEmpty()?display:index.data(Qt::ToolTipRole).toString();
                            a->setEnabled(false);a->setProperty("gamepadInformation",true);a->setProperty("gamepadHint",body);
                        }
                    }
                });
        auto populate=std::make_shared<std::function<void()>>();
        *populate=[this,list,table,state,update,achievements,cheats,detail]{
            list->setProperty("gamepadRebuilding",true);
            for(auto& m:state->menus)if(m)delete m.data();
            for(auto& a:state->actions)if(a)delete a.data();
            state->menus.clear();state->actions.clear();state->rows.clear();
            auto* model=table->model();
            QAction* before=nullptr;for(auto* a:list->actions())if(!a->property("gamepadListHeader").toBool()){before=a;break;}
            auto insert=[&](QAction* a){list->insertAction(before,a);state->actions.push_back(a);};
            for(int row=0;row<model->rowCount();++row){
                auto* a=new QAction(list);a->setMenu(detail);insert(a);
                QPersistentModelIndex anchor(model->index(row,0));a->setProperty("gamepadModelIndex",QVariant::fromValue(anchor));state->rows.push_back({a,anchor});
                if(cheats){a->setCheckable(true);a->setProperty("gamepadToggleOnConfirm",true);
                    connect(a,&QAction::triggered,this,[this,table,anchor,update](bool checked){
                        if(anchor.isValid()){table->selectRow(anchor.row());table->model()->setData(anchor,checked?Qt::Checked:Qt::Unchecked,Qt::CheckStateRole);}
                        update();refresh();
                    });
                }

            }
            if(!model->rowCount()){auto* a=new QAction(loc("Список пуст"),list);a->setEnabled(false);insert(a);}
            update();list->setProperty("gamepadRebuilding",false);ui.refreshPage();
            emit ui.pageViewportChanged(list);
        };
        connect(&ui,&GamepadMenu::pageOpened,list,[list,populate](QMenu* page){if(page==list)(*populate)();});
        auto* model=table->model();
        auto refreshList=[this,list,state,populate]{
            if(ui.activePage()==list&&!state->pending){state->pending=true;QTimer::singleShot(0,list,[this,list,state,populate]{state->pending=false;if(ui.activePage()==list)(*populate)();});}
            refresh();
        };
        connect(model,&QAbstractItemModel::dataChanged,list,[update](const QModelIndex& first,const QModelIndex& last){update(first.row(),last.row());});
        connect(model,&QAbstractItemModel::modelReset,list,refreshList);
        connect(model,&QAbstractItemModel::rowsInserted,list,refreshList);
        connect(model,&QAbstractItemModel::rowsRemoved,list,refreshList);
        connect(model,&QAbstractItemModel::layoutChanged,list,refreshList);
        connect(&ui,&GamepadMenu::pageClosed,list,[list,populate](QMenu* page){if(page&&page->parent()==list)(*populate)();});
        if(achievements)connect(&ui,&GamepadMenu::pageViewportChanged,list,[this,list,table,state](QMenu* page){
            if(page!=list||state->badgesPending)return;
            state->badgesPending=true;
            QTimer::singleShot(0,list,[this,list,table,state]{
                state->badgesPending=false;int first=table->model()->rowCount(),last=-1;
                for(auto* a:ui.visiblePageActions(list)){const auto index=a->property("gamepadModelIndex").value<QPersistentModelIndex>();if(index.isValid()){first=std::min(first,index.row());last=std::max(last,index.row());}}
                if(last>=first)QMetaObject::invokeMethod(&dialog,"requestBadgeRows",Qt::DirectConnection,Q_ARG(int,first),Q_ARG(int,last-first+1));
            });
        });
    }
};
}
int GamepadForm::exec(GamepadMenu& ui,QDialog& dialog,QListWidget* navigation,QStackedWidget* pages,const QSet<int>& excluded){
    Presenter presenter(ui,dialog);QEventLoop loop;
    presenter.compactSettings=navigation&&pages;
    if(dialog.findChild<QTableView*>())presenter.root.setProperty("gamepadRichList",true);
    if(navigation&&pages){
        presenter.root.setTitle(loc("Настройки"));
        for(int i=0;i<navigation->count();++i){if(excluded.contains(i))continue;auto* page=presenter.root.addMenu(i==3?loc("Запись ввода и видео"):navigation->item(i)->text());page->setProperty("gamepadSettingsIndex",i);
            QObject::connect(&ui,&GamepadMenu::pageOpened,page,[&,page,i](QMenu* opened){if(opened!=page)return;navigation->setCurrentRow(i);if(page->actions().isEmpty()){auto* form=pages->widget(i)->findChild<QFormLayout*>();if(form&&pages->widget(i)->objectName()!=QStringLiteral("netplaySettingsPage"))presenter.layout(page,form);else presenter.field(page,pages->widget(i));}presenter.refresh();});
            QObject::connect(navigation,&QListWidget::currentRowChanged,page,[&,page,i](int row){if(row==i&&ui.activePage()!=page&&!presenter.root.property("gamepadApplying").toBool())QTimer::singleShot(0,page,[&,page,i]{if(navigation->currentRow()==i&&ui.activePage()!=page){ui.openPage(page);presenter.refresh();}});});
        }

    }else presenter.layout(&presenter.root,dialog.layout());
    QObject::connect(&dialog,&QDialog::finished,&loop,&QEventLoop::quit);
    bool finished=false;
    QObject::connect(&dialog,&QDialog::finished,&loop,[&]{finished=true;});
    const auto finish=[&]{
        if(navigation&&pages){
            presenter.root.setProperty("gamepadApplying",true);
            if(auto* buttons=dialog.findChild<QDialogButtonBox*>())if(auto* ok=buttons->button(QDialogButtonBox::Ok))ok->click();
            presenter.root.setProperty("gamepadApplying",false);
            if(!finished&&!ui.isVisible())dialog.reject();
            else if(!finished)QTimer::singleShot(0,&loop,[&]{
                ui.openPage(&presenter.root);
                for(auto* a:presenter.root.actions())if(auto* page=a->menu();page&&page->property("gamepadSettingsIndex").toInt()==navigation->currentRow()){ui.openPage(page);break;}
                presenter.refresh();
            });
        }else dialog.reject();
    };
    QObject::connect(&ui,&GamepadMenu::pageClosed,&loop,[&](QMenu* page){if(page==&presenter.root)finish();});
    QObject::connect(&ui,&GamepadMenu::pickerCancelled,&loop,finish);
    presenter.refresh();ui.openPage(&presenter.root);loop.exec();const int result=dialog.result();QObject::disconnect(&ui,nullptr,&loop,nullptr);ui.dismissPage(&presenter.root);return result;
}
