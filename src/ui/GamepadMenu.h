#pragma once
#include "GamepadTextScroll.h"
#include "input/MenuNavigation.h"
#include "MenuSound.h"
#include <QElapsedTimer>
#include <QWidget>
#include <QImage>
#include <QPointer>
#include <QVector>
#include <QVariantAnimation>
#include <functional>
class InputManager;
class QAction;
class QMenu;
class QSettings;
class GamepadLibrary;
class GameView;
// UI never enters game captures or recordings.
class GamepadMenu final : public QWidget {
    Q_OBJECT
public:
#ifdef Q_OS_ANDROID
    using QWidget::update;
    void update();
    void paintOverlay(QPainter&);
    bool usesGameSurface() const;
#endif
    void restoreFocus();
    enum class Theme { Automatic, Light, Dark };
    void setSoundsEnabled(bool enabled) { soundsEnabled_=enabled; }
    bool soundsEnabled() const { return soundsEnabled_; }
    void playSound(MenuSound sound);
    void setTheme(Theme theme);
    Theme theme() const { return theme_; }
    bool darkTheme() const;
    explicit GamepadMenu(QWidget* parent = nullptr);
    void addEntry(QAction* action, int section = 0, bool adjustable = false);
    void setBackground(const QImage& image, double aspect, bool stretch);
    void clearBackground();
    void setGameTitle(const QString& title);
    void setDeviceHints(const QString& name, const QString& confirm, const QString& back, const QString& sections = {});
    void navigate(MenuNavigation navigation, bool pointer = false);
    void usePointer();
    bool pointerMoved(const QPoint& globalPosition);
    void setInputManager(InputManager* input);
    int keyNavigation(const QKeyEvent& event) const;
    QString confirmLabel() const;
    QString backLabel() const;
    QString sectionLabel() const;
    void useKeyboard();
    void useGamepad();
    void useNavigation();
    void setTouchInterface() { touchInterface_=true; }
    bool touchInterface() const { return touchInterface_; }
    bool showControlHints() const { return !touchInterface_ || (!keyboardHints_ && !confirm_.isEmpty()); }
    void setTouchRange(QAction* action,double value,double low,double high,double step,
                       const QString& title={},const QString& display={});
    bool touchAdjust(QPoint start,int x);
    void setConfirmPressed(bool pressed, bool keyboard = false);
    void cancelPress();
    void touchTap(QPoint start,QPoint end);
    bool touchScroll(QPoint origin,int pixels);
    bool handleKey(QKeyEvent* event);
    std::function<bool(QKeyEvent*)> keyInterceptor;
    bool interceptKey(QKeyEvent* event) { return keyInterceptor && keyInterceptor(event); }
    void resetSelection();
    void configureLibrary(QSettings& settings, const QString& dataPath);
    void showLibrary();
    void chooseFile(const QString& title, const QString& directory, const QStringList& suffixes,
                    std::function<bool(const QString&)> selected, bool browseFiles=true);
    QString inputDialog(const QString& title, const QString& value, int mode,
                        const QStringList& suffixes = {}, bool secret = false);
    void dismissPage(QMenu* menu);
    void refreshPage();
    QList<QAction*> visiblePageActions(QMenu* menu) const;
    GamepadLibrary* filePicker() const { return filePicker_; }
    GamepadLibrary* library() const { return library_; }
    QAction* selectedAction() const;
    QMenu* activePage() const;
    void openPage(QMenu* menu);
    void setActionHint(QAction* action, const QString& hint);
    static bool hasSubmenu(const QAction* action);
    static QString actionCaption(const QAction* action);
signals:
    void pickerCancelled();
    void soundRequested(MenuSound sound);
    void activated(QAction* action);
    void adjusted(QAction* action, int direction);
    void touchValueChanged(QAction* action,double value);
    void backRequested();
    void pageOpened(QMenu* menu);
    void pageClosed(QMenu* menu);
    void pageViewportChanged(QMenu* menu);
protected:
    bool eventFilter(QObject*, QEvent*) override;
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void changeEvent(QEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void hideEvent(QHideEvent*) override;
    void wheelEvent(QWheelEvent*) override;
private:
#ifdef Q_OS_ANDROID
    GameView* gameView_=nullptr;
#endif
    void paintMenu(QPainter&);
    InputManager* input_ = nullptr;
    int confirmPhysicalKey_ = 0;
    GamepadTextScroll textScroll_{*this};
    bool soundsEnabled_=true;
    QElapsedTimer soundClock_;
    MenuSound lastSound_=MenuSound::Move;
    GamepadLibrary* library_ = nullptr;
    GamepadLibrary* filePicker_ = nullptr;
    QSettings* settings_ = nullptr;
    QString dataPath_;
    std::function<bool(const QString&)> fileSelected_;
    quint64 pickerGeneration_=0;
    GamepadLibrary* activeBrowser() const;
    void closeFilePicker();
    struct Entry { QPointer<QAction> action; int section; bool adjustable; };
    QVector<Entry> entries_;
    struct Page { QPointer<QMenu> menu; int parentSelection=0, parentFirst=0; };
    QVector<Page> pages_;
    QVariantAnimation slide_;
    QVector<QRect> slideFrom_;
    int slideFirst_ = 0;
    QPointer<QMenu> departingMenu_;
    int departingFirst_=0, departingSelection_=0;
    QRect departingTarget_;
    bool departing_=false;
    void finishSlide();
    QVector<QRect> columnPositions() const;
    void startSlide(QVector<QRect> from, int first);
    QRect targetPanelRect(int depth) const;
    int paintedFirstDepth() const;
    QAction* backAction_ = nullptr;
    void activateAction(QAction* action);
    bool actionAvailable(QAction* action) const;
    bool backPage();
    void clearPages();
    QImage background_;
    double backgroundAspect_ = 4.0/3.0;
    bool backgroundStretch_ = false;
    QString title_, device_, confirm_, back_, sections_;
    bool keyboardHints_=true, touchInterface_=false;
    Theme theme_ = Theme::Automatic;
    QPoint hiddenPointerPosition_;
    int hoveredTab_ = -1;
    int hoveredDepth_ = -1, hoveredRow_ = -1;
    QRect pressedBounds_;
    int pressedRow_ = -1, pressedTab_ = -1;
    enum class PressSource { None, Mouse, Keyboard, Gamepad };
    PressSource pressSource_ = PressSource::None;
    bool pressedInside_ = false;
    QPointer<QAction> pressedAction_;
    void clearMousePress();
    int rowAt(const QPoint& point, int depth = -1) const;
    int depthAt(const QPoint& point) const;
    int firstDepth() const;
    int columnWidth() const;
    int firstAt(int depth) const;
    int selectionAt(int depth) const;
    int tabAt(const QPoint& point) const;
    int section_ = 0, selected_ = 0, first_ = 0;
    int touchDepth_=-1, touchOffset_=0;
    void endTouchScroll();
    qreal scale() const;
    QRect panelRect(int depth = -1) const;
    QRect rowsRect(int depth = -1) const;
    int bottomEntry(int depth) const;
    QRect entryRect(int depth, int row) const;
    int rowHeight(int depth=-1) const;
    struct RowViewport { int offset, first, end; };
    RowViewport rowViewport(int depth,int height,int ordinary) const;
    QRect rowBounds(const QRect& area,int step,int offset,int row,bool pinned) const;
    int arrowWidth(const QRect& row) const;
    void openActionPage(QAction* action);
    QPointer<QMenu> viewportMenu_;
    int viewportFirst_=-1, viewportCount_=-1;
    QVector<Entry> visibleEntries(int depth = -1) const;
    void ensureSelection();
    void selectSection(int section);
};
