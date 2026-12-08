#include "GamepadDialogs.h"
#include "GamepadMenu.h"
#include "GamepadForm.h"
#include "i18n/Localization.h"
#include <QRegularExpression>
#include <QFileInfo>
namespace {
GamepadMenu* menu(QWidget* parent){
    if(!parent)return nullptr;
    QWidget* root=parent;while(root->parentWidget())root=root->parentWidget();
    auto* ui=root->findChild<GamepadMenu*>();return ui&&ui->isVisible()&&ui->isEnabled()?ui:nullptr;
}
QStringList suffixes(const QString& filter){
    QStringList result;static const QRegularExpression re(QStringLiteral(R"(\*\.([A-Za-z0-9]+))"));
    auto matches=re.globalMatch(filter);while(matches.hasNext()){auto s=matches.next().captured(1);if(!result.contains(s))result.append(s);}return result;
}
QMessageBox::StandardButton message(QWidget* parent,QMessageBox::Icon icon,const QString& title,const QString& text,QMessageBox::StandardButtons buttons,QMessageBox::StandardButton def){
    QMessageBox box(icon,title,text,buttons,parent);box.setTextFormat(Qt::PlainText);box.setDefaultButton(def);
    if(auto* ui=menu(parent)){GamepadForm::exec(*ui,box);return box.standardButton(box.clickedButton());}
    return QMessageBox::StandardButton(box.exec());
}
}
QString GamepadDialogs::getOpenFileName(QWidget* parent,const QString& title,const QString& directory,const QString& filter,QString* selected,QFileDialog::Options options){
    if(auto* ui=menu(parent))return ui->inputDialog(title,directory,0,suffixes(filter));
    return QFileDialog::getOpenFileName(parent,title,directory,filter,selected,options);
}
QString GamepadDialogs::getExistingDirectory(QWidget* parent,const QString& title,const QString& directory,QFileDialog::Options options){
    if(auto* ui=menu(parent))return ui->inputDialog(title,directory,2);
    return QFileDialog::getExistingDirectory(parent,title,directory,options);
}
QString GamepadDialogs::getSaveFileName(QWidget* parent,const QString& title,const QString& proposal,const QString& filter,QString* selected,QFileDialog::Options options){
    auto* ui=menu(parent);if(!ui)return QFileDialog::getSaveFileName(parent,title,proposal,filter,selected,options);
    QString path=ui->inputDialog(title,proposal,1,suffixes(filter));if(path.isEmpty())return {};
    if(QFileInfo(path).suffix().isEmpty()){auto list=suffixes(filter);if(!list.isEmpty())path+='.'+list.front();}
    if(QFileInfo::exists(path)&&!options.testFlag(QFileDialog::DontConfirmOverwrite)){
        if(message(parent,QMessageBox::Question,title,Localization::text(QStringLiteral("Заменить существующий файл?")),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return {};
    }
    return path;
}
QMessageBox::StandardButton GamepadDialogs::warning(QWidget* p,const QString& title,const QString& text,QMessageBox::StandardButtons b,QMessageBox::StandardButton d){return message(p,QMessageBox::Warning,title,text,b,d);}
QMessageBox::StandardButton GamepadDialogs::information(QWidget* p,const QString& title,const QString& text,QMessageBox::StandardButtons b,QMessageBox::StandardButton d){return message(p,QMessageBox::Information,title,text,b,d);}
