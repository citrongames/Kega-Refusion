#pragma once

#include "../input/InputManager.h"

#include <QWidget>
#include <QMap>
#include <QSet>
#include <QVector>

class QHideEvent;
class QCheckBox;
class QComboBox;
class QKeyEvent;
class QKeySequence;
class QLabel;
class QPushButton;
class QSlider;
class QTableWidget;
class QTabBar;
class ControllerDiagram;
class MenuControlsPage;

class ControlsPage final : public QWidget {
    Q_OBJECT
public:
    struct ViewState {
        int profile = 0;
        int player = 0;
        bool commands = false;
        bool interfaceControls = false;
    };
    explicit ControlsPage(InputManager& input, QWidget* parent = nullptr);
    ~ControlsPage() override;
    ViewState viewState() const;
    void setViewState(const ViewState& state);
    void setExternalFeedback(bool external);
    bool validate();
    bool apply();
    void setHardwareConfigurationLocked(bool locked);
    void setTopologyLocked(bool locked);
    void cancelCapture();

signals:
    void feedbackChanged(const QString& message, bool error);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    ConsoleProfile selectedProfile() const;
    int selectedPlayer() const;
    ControllerAdapter selectedAdapter() const;
    bool selectedJCart() const;
    unsigned selectedJCartBase() const;
    bool selectedJCartPlayer(int player) const;
    PlayerMapping displayMapping() const;
    int draftKey() const;
    PlayerMapping& draft();
    QVector<QString> resolvedDeviceKeys(bool selectedAutomatic = false) const;
    QString padName(const PlayerMapping& mapping, int target) const;
    void refreshPadLabels();
    QVector<int> activeGameTargets();
    void refreshPlayerChoices();
    bool commandTabSelected() const;
    bool menuTabSelected() const;
    void updateTabPages();
    QString captureDeviceKey();
    void refreshDevices();
    void refreshContents();
    void fillGameTable();
    void fillCommandTable();
    void selectTarget(int target);
    void refreshPadCell(int target);
    void refreshKeyboardCell(int target);
    void refreshMouseCell(int target);
    void onMouseChanged(int target, int slot, int button);
    void updateActionButtons();
    void setFeedback(const QString& message, bool warning = false);
    void selectFailure(int profile, int player, bool commandTab = false);
    bool onKeyboardChanged(int target, const QKeySequence& sequence, bool replace = false);
    int openingPlayer(const QString& device) const;
    void assignPadBinding(int player, int target, const PadBinding& binding, bool replace);
    void clearGameKeyConflicts(int key, int profileFilter = -1, int exceptPlayer = -1,
                               int exceptTarget = -1);
    void clearCommandKeyConflicts(int key, int exceptTarget = -1);
    void clearBinding(int target, int column);
    void setCaptureTarget(int target, int column = 0);
    void beginCaptureFor(int target, int column = 0);
    void startSequence();
    void advanceSequence();
    void skipCapture();
    void stopCapture();
    void onCaptured(const PadBinding& binding);
    void onCaptureCancelled();
    bool validateDrafts();

    InputManager& input_;
    QComboBox* profileBox_ = nullptr;
    QComboBox* playerBox_ = nullptr;
    QComboBox* adapterBox_ = nullptr;
    QLabel* adapterLabel_ = nullptr;
    QComboBox* deviceBox_ = nullptr;
    QLabel* deviceTypeLabel_ = nullptr;
    QComboBox* deviceTypeBox_ = nullptr;
    QCheckBox* showCrosshairBox_ = nullptr;
    QCheckBox* backgroundGamepadBox_ = nullptr;
    QCheckBox* mouseCaptureBox_ = nullptr;
    QCheckBox* secondJustifierBox_ = nullptr;
    QLabel* aimSourceLabel_ = nullptr;
    QComboBox* aimSourceBox_ = nullptr;
    QLabel* analogSensitivityLabel_ = nullptr;
    QSlider* analogSensitivitySlider_ = nullptr;
    QLabel* analogSensitivityValue_ = nullptr;
    QLabel* controllerTypeLabel_ = nullptr;
    QComboBox* controllerTypeBox_ = nullptr;
    QSlider* deadzoneSlider_ = nullptr;
    QLabel* deadzoneValue_ = nullptr;
    QLabel* feedback_ = nullptr;
    QTabBar* tabs_ = nullptr;
    QWidget* gamePage_ = nullptr;
    QWidget* commandPage_ = nullptr;
    MenuControlsPage* menuPage_ = nullptr;
    QWidget* mappingActions_ = nullptr;
    QTableWidget* gameTable_ = nullptr;
    QTableWidget* commandTable_ = nullptr;
    ControllerDiagram* diagram_ = nullptr;
    QPushButton* assignButton_ = nullptr;
    QPushButton* sequenceButton_ = nullptr;
    QPushButton* skipButton_ = nullptr;
    QPushButton* clearKeyButton_ = nullptr;
    QPushButton* clearButton_ = nullptr;
    QMap<int, PlayerMapping> drafts_;
    QMap<int, QVector<int>> commandKeyDrafts_;
    bool dirtyCommandKeys_ = false;
    QMap<int, ControllerAdapter> adapterDrafts_;
    QMap<int, bool> ordinaryConnectionDrafts_;
    QMap<int, bool> adapterConnectionDrafts_;
    QSet<int> dirtyAdapters_;
    QSet<int> dirty_;
    QSet<int> captureKeysDown_;
    QMap<QString, QString> knownDevices_;
    QVector<int> sequence_;
    int sequenceIndex_ = 0;
    int sequenceColumn_ = 0;
    int captureColumn_ = 0;
    int captureTarget_ = -1;
    int selectedTarget_ = -1;
    bool refreshing_ = false;
    bool skipping_ = false;
    bool externalFeedback_ = false;
};
