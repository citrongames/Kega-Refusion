#pragma once
#include <QFileDialog>
#include <QMessageBox>
namespace GamepadDialogs {
QString getOpenFileName(QWidget*,const QString&,const QString& = {},const QString& = {},QString* =nullptr,QFileDialog::Options={});
QString getSaveFileName(QWidget*,const QString&,const QString& = {},const QString& = {},QString* =nullptr,QFileDialog::Options={});
QString getExistingDirectory(QWidget*,const QString&,const QString& = {},QFileDialog::Options=QFileDialog::ShowDirsOnly);
QMessageBox::StandardButton warning(QWidget*,const QString&,const QString&,QMessageBox::StandardButtons=QMessageBox::Ok,QMessageBox::StandardButton=QMessageBox::NoButton);
QMessageBox::StandardButton information(QWidget*,const QString&,const QString&,QMessageBox::StandardButtons=QMessageBox::Ok,QMessageBox::StandardButton=QMessageBox::NoButton);
}
