#include "GamepadForm.h"
#include "GamepadMenu.h"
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
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPersistentModelIndex>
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
    Presenter(GamepadMenu& u,QDialog& d):ui(u),dialog(d),root(d.windowTitle()){}
    void refresh(){for(const auto& update:updates)update();ui.update();}
    void field(QMenu* menu,QWidget* widget,QString name={}) {
        if(!widget)return;
        if(auto* scroll=qobject_cast<QScrollArea*>(widget)){field(menu,scroll->widget(),name);return;}
        if(auto* group=qobject_cast<QGroupBox*>(widget)){
            auto* sub=menu->addMenu(group->title());layout(sub,group->layout());return;
        }
        if(auto* table=qobject_cast<QTableView*>(widget)){tablePage(menu,table);return;}
        if(auto* label=qobject_cast<QLabel*>(widget)){
            auto* action=menu->addAction(QString());action->setEnabled(false);action->setProperty("gamepadInformation",true);
            updates.push_back([action,label,name]{action->setVisible(!label->isHidden()&&!label->text().isEmpty());action->setText(name.isEmpty()?label->text():name+" "+label->text());action->setProperty("gamepadHint",label->text());});return;
        }
        if(auto* button=qobject_cast<QAbstractButton*>(widget)) {
            const auto own=button->text().isEmpty()?button->accessibleName():button->text();
            if(!own.isEmpty())name=own;
            if(name.isEmpty())name=button->toolTip();
            auto* action=menu->addAction(name);action->setObjectName(button->objectName());action->setCheckable(button->isCheckable());
            updates.push_back([action,button,name]{action->setText(button->text().isEmpty()?name:button->text());action->setEnabled(button->isEnabled());if(action->isCheckable())action->setChecked(button->isChecked());});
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
            auto* action=menu->addAction(name);action->setObjectName(widget->objectName());
            updates.push_back([action,line,name]{action->setText(name+" "+(line->echoMode()==QLineEdit::Normal?line->text():QString(line->text().size(),QChar(0x2022))));action->setEnabled(line->isEnabled()&&!line->isReadOnly());});
            connect(action,&QAction::triggered,this,[this,line,name]{auto text=ui.inputDialog(name,line->text(),3,{},line->echoMode()!=QLineEdit::Normal);if(!text.isNull())line->setText(text);refresh();});return;
        }
        std::function<void(int)> adjust;std::function<QString()> value;
        if(auto* spin=qobject_cast<QSpinBox*>(widget)){adjust=[spin](int d){spin->stepBy(d);};value=[spin]{return spin->text();};}
        else if(auto* spin=qobject_cast<QDoubleSpinBox*>(widget)){adjust=[spin](int d){spin->stepBy(d);};value=[spin]{return spin->text();};}
        else if(auto* slider=qobject_cast<QSlider*>(widget)){adjust=[slider](int d){slider->setValue(slider->value()+d*slider->singleStep());};value=[slider]{return QString::number(slider->value());};}
        if(adjust){auto* action=menu->addAction(name);action->setProperty("gamepadAdjustable",true);
            updates.push_back([action,widget,name,value]{action->setText(name+" "+value());action->setEnabled(widget->isEnabled());});
            connect(action,&QAction::triggered,this,[this,adjust]{adjust(1);refresh();});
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
        for(int i=0;i<box->count();++i){auto* item=box->itemAt(i);if(item->widget())field(menu,item->widget(),name);else layout(menu,item->layout(),name);}
    }
    void tablePage(QMenu* parent,QTableView* table) {
        auto* list=parent->addMenu(loc("Список"));int* first=new int(0);connect(list,&QObject::destroyed,this,[first]{delete first;});
        auto populate=std::make_shared<std::function<void()>>();
        // Bounded page: a large cheat/achievement collection never creates thousands of menus.
        *populate=[this,list,table,first]{qDeleteAll(list->findChildren<QMenu*>(QString(),Qt::FindDirectChildrenOnly));list->clear();auto* model=table->model();*first=std::max(0,std::min(*first,(std::max(1,model->rowCount())-1)/40*40));
            auto more=[this,list,first](const QString& name,int step){auto* a=list->addAction(name);connect(a,&QAction::triggered,this,[this,list,first,step]{*first+=step;emit ui.pageOpened(list);});};
            if(*first)more(loc("Предыдущие"),-40);
            for(int row=*first;row<std::min(*first+40,model->rowCount());++row){
                QString title;for(int col=0;col<model->columnCount();++col){const auto text=model->index(row,col).data().toString();if(!text.isEmpty()){title=text.section('\n',0,0);break;}}
                if(title.isEmpty())title=QString::number(row+1);
                auto* detail=list->addMenu(title);QPersistentModelIndex anchor(model->index(row,0));
                connect(&ui,&GamepadMenu::pageOpened,detail,[this,detail,table,anchor](QMenu* page){if(page!=detail||!anchor.isValid())return;detail->clear();auto* model=table->model();table->selectRow(anchor.row());
                    for(int col=0;col<model->columnCount();++col){QPersistentModelIndex index(model->index(anchor.row(),col));const auto flags=model->flags(index);const QString heading=model->headerData(col,Qt::Horizontal).toString();
                        QString display=index.data().toString();if(display.isEmpty())display=index.data(Qt::AccessibleTextRole).toString();
                        if(heading.isEmpty()&&display.isEmpty()&&!(flags&(Qt::ItemIsEditable|Qt::ItemIsUserCheckable)))continue;
                        auto* a=detail->addAction(heading+" "+display);
                        if(flags&Qt::ItemIsUserCheckable){a->setCheckable(true);a->setChecked(index.data(Qt::CheckStateRole).toInt()==Qt::Checked);connect(a,&QAction::triggered,this,[this,index,model,detail](bool checked){if(index.isValid())model->setData(index,checked?Qt::Checked:Qt::Unchecked,Qt::CheckStateRole);refresh();ui.dismissPage(detail);});}
                        else if(flags&Qt::ItemIsEditable)connect(a,&QAction::triggered,this,[this,index,model,heading,a]{if(!index.isValid())return;auto text=ui.inputDialog(heading,index.data().toString(),3);if(!text.isNull())model->setData(index,text);a->setText(heading+" "+index.data().toString());refresh();});
                        else {
                            const QString body=index.data(Qt::ToolTipRole).toString().isEmpty()?index.data().toString():index.data(Qt::ToolTipRole).toString();
                            if(body.size()>70||body.contains('\n')){auto* info=new QMenu(heading,detail);info->setProperty("gamepadBody",body);a->setMenu(info);}
                            else {a->setEnabled(false);a->setProperty("gamepadInformation",true);a->setProperty("gamepadHint",body);}
                        }
                    }
                });
            }
            if(*first+40<model->rowCount())more(loc("Следующие"),40);
            if(!model->rowCount()){auto* a=list->addAction(loc("Список пуст"));a->setEnabled(false);}
            ui.update();
        };
        connect(&ui,&GamepadMenu::pageOpened,list,[list,populate](QMenu* page){if(page==list)(*populate)();});
        auto* model=table->model();auto refreshList=[this,list,populate]{if(ui.activePage()==list)QTimer::singleShot(0,list,[this,list,populate]{if(ui.activePage()==list)(*populate)();});refresh();};
        connect(model,&QAbstractItemModel::modelReset,list,refreshList);connect(model,&QAbstractItemModel::rowsInserted,list,refreshList);connect(model,&QAbstractItemModel::rowsRemoved,list,refreshList);
    }
};
}
int GamepadForm::exec(GamepadMenu& ui,QDialog& dialog,QListWidget* navigation,QStackedWidget* pages,const QSet<int>& excluded){
    Presenter presenter(ui,dialog);QEventLoop loop;
    if(navigation&&pages){
        presenter.root.setTitle(loc("Настройки"));
        for(int i=0;i<navigation->count();++i){if(excluded.contains(i))continue;auto* page=presenter.root.addMenu(i==3?loc("Запись ввода и видео"):navigation->item(i)->text());
            QObject::connect(&ui,&GamepadMenu::pageOpened,page,[&,page,i](QMenu* opened){if(opened!=page)return;navigation->setCurrentRow(i);if(page->actions().isEmpty()){auto* form=pages->widget(i)->findChild<QFormLayout*>();if(form)presenter.layout(page,form);else presenter.field(page,pages->widget(i));}presenter.refresh();});
            QObject::connect(navigation,&QListWidget::currentRowChanged,page,[&,page,i](int row){if(row==i&&ui.activePage()!=page)QTimer::singleShot(0,page,[&,page,i]{if(navigation->currentRow()==i&&ui.activePage()!=page){ui.openPage(page);presenter.refresh();}});});
        }
        if(auto* buttons=dialog.findChild<QDialogButtonBox*>())presenter.field(&presenter.root,buttons);
    }else presenter.layout(&presenter.root,dialog.layout());
    QObject::connect(&dialog,&QDialog::finished,&loop,&QEventLoop::quit);
    QObject::connect(&ui,&GamepadMenu::pageClosed,&loop,[&](QMenu* page){if(page==&presenter.root)dialog.reject();});
    QObject::connect(&ui,&GamepadMenu::pickerCancelled,&loop,[&]{dialog.reject();});
    presenter.refresh();ui.openPage(&presenter.root);loop.exec();const int result=dialog.result();QObject::disconnect(&ui,nullptr,&loop,nullptr);ui.dismissPage(&presenter.root);return result;
}
