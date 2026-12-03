#pragma once
#include "core/TasTypes.h"
#include <QDialog>
#include <optional>
class QTableView;
class QListWidget;
class QToolButton;
class QMenu;
class QLabel;
class QSpinBox;
class QCheckBox;
class QPushButton;
class TasTableModel;

class TasEditorDialog final : public QDialog {
    Q_OBJECT
public:
    explicit TasEditorDialog(QWidget* parent=nullptr);
    void setSnapshot(const TasSnapshot& snapshot);
    bool confirmDiscard();
    void setDefaultDirectory(const QString& path){directory_=path;}
signals:
    void command(const TasCommand& command);
protected:
    void reject() override;
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
private:
    void requestRows();
    void openProject(bool import);
    void saveProject(bool exportMovie=false);
    void send(TasCommand::Kind kind);
    void selectRange();
    void editRange(TasCommand::Kind kind);
    std::pair<quint64,quint64> selectedRange() const;
    TasSnapshot snapshot_;
    TasTableModel* model_;
    QTableView* grid_;
    QToolButton* players_;
    QMenu* playersMenu_;
    unsigned playerMask_=0xff,availablePlayers_=0;
    void updatePlayerSelection();
    QListWidget* markers_;
    QListWidget* branches_;
    QLabel* mode_;
    QSpinBox* frame_;
    QLabel* status_;
    QLabel* error_;
    QCheckBox* follow_;
    QPushButton* play_;
    QPushButton* record_;
    QPushButton* undo_;
    QPushButton* redo_;
    quint64 request_=0;
    QString directory_;
    bool rowsQueued_=false;
    std::optional<std::pair<quint64,quint64>> range_;
    QLabel* rangeLabel_;
};
