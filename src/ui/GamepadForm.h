#pragma once
#include <QDialog>
#include <QSet>
class GamepadMenu;
class QListWidget;
class QStackedWidget;
// Presents the existing dialog's fields/models/actions. The dialog remains the
// owner of validation, settings drafts and commit/cancel behavior.
namespace GamepadForm {
int exec(GamepadMenu&, QDialog&, QListWidget* navigation=nullptr,
         QStackedWidget* pages=nullptr, const QSet<int>& excluded={});
}
