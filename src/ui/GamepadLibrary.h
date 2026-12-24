#pragma once
#include "GamepadTextScroll.h"
#include "GameLibrary.h"
#include "GamepadKeyboardLayouts.h"
#include "input/MenuNavigation.h"
#include <QWidget>
#include <QSettings>
#include <QTimer>
#include <optional>
class GamepadMenu;
class QKeyEvent;
class GamepadLibrary final : public QWidget {
    Q_OBJECT
public:
#ifdef Q_OS_ANDROID
    using QWidget::update;
    void update();
#endif
    enum class Page { Recent, All, Favorites, Files, Folders, Archive };
    enum class View { Covers, List };
    View view(Page page) const;
    explicit GamepadLibrary(GamepadMenu* parent, QSettings& settings, const QString& dataPath);
    void open();
    void openFilePicker(const QString& title, const QString& directory, const QStringList& suffixes, bool browseFiles=true);
    void setPickerMode(int mode, const QString& value = {}, bool secret = false);
    void setMediaRoot(const QString& path) { mediaRoot_=path; if(isVisible())configureMedia(); }
    void setRecent(const QStringList& paths);
    void navigate(MenuNavigation nav);
    void confirm(bool pressed, bool keyboard=false);
    void cancelPress();
    bool touchShelf(QPoint pos) const {
        return shelf() && !details_ && !actionsOpen_ && !keyboard_ &&
               pos.y()>=layoutY(225) && pos.y()<layoutY(225)+cardHeight();
    }
    bool touchScroll(int pixels);
    void beginTouch(QPoint pos);
    void tapTouch(QPoint pos);
    bool handleKey(QKeyEvent* event);
#ifdef Q_OS_ANDROID
    void trimImages(bool restore);
    void addDocumentRoot(const QString& path);
    bool atRoot() const { return !details_ && !keyboard_ && !actionsOpen_ && history_.isEmpty(); }
#endif
    void refresh();
    void setMessage(const QString& message);
    Page page() const { return page_; }
    void selectPage(Page page);
    const QVector<GameLibrary::Entry>& rows() const { return rows_; }
    GameLibrary* catalog() { return &catalog_; }
    void activateSelected();
signals:
#ifdef Q_OS_ANDROID
    void chooseDocument(bool tree);
#endif
    void backRequested();
    void openRequested(const QString& path, int member, const QString& memberName, qint64 memberSize);
    void missingPaths(const QStringList& paths);
    void favoritesChanged();
    void recentRemoved(const QString& path);
    void fileSelected(const QString& path);
protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void hideEvent(QHideEvent*) override;
    void resizeEvent(QResizeEvent*) override;
private:
    friend class GamepadMenu;
    void paintPage(QPainter&);
    int keyboardConfirmKey_=0;
    GamepadTextScroll textScroll_{*this};
    GamepadTextScroll descriptionScroll_{*this};
    GamepadTextScroll pathScroll_{*this};
    GamepadMenu* menu_;
    QString mediaRoot_;
    QSettings& settings_;
    GameLibrary catalog_;
    GamepadKeyboardLayouts keyboardLayouts_;
    int layout_=0;
    QString layoutName_;
    bool altGr_=false;
    QTimer rebuild_, hold_, messageExpiry_;
    bool rowsPending_=false;
    QStringList recent_,favorites_,roots_;
    QString query_,filter_,directory_,message_;
    QVector<GameLibrary::Entry> rows_,files_;
    Page page_=Page::Recent;
    View views_[3]{View::Covers,View::List,View::Covers};
    void setView(View view);
    int selections_[6]{}, first_=-1, toolbar_=-1;
    int touchOffset_=0, popupOffset_=-1;
    bool scrolled_=false;
    void finishTouchScroll();
    int tabFocus_=-1, toolbarReturn_=0;
    bool hasSearchClear() const;
    bool showOpenGame() const;
    // Row -1 is the open shortcut. Real rows keep their catalog indices.
    int firstItem() const { return showOpenGame() ? -1 : 0; }
    bool hasSelection() const { return selection()>=0 && selection()<rows_.size(); }
    bool hasContent() const { return !rows_.isEmpty() || showOpenGame(); }
    int selectedItem() const;
    int pressed_=-1, pressSource_=0;
    bool pointerInside_=false;
    struct Hit { QRect rect; int id; };
    QVector<Hit> hits_;
    bool filePicker_=false;
    QString pickerTitle_, outputName_;
#ifdef Q_OS_ANDROID
    class QLineEdit* touchEditor_=nullptr;
    void openTouchEditor();
    void closeTouchEditor();
    void positionTouchEditor();
#endif
    int pickerMode_=0; // 0 open, 1 save, 2 directory, 3 text
    bool secret_=false;
    QStringList pickerSuffixes_;
    bool folderChoice_=false, keyboard_=false, pathKeyboard_=false, uppercase_=false;
    QString edit_;
    int key_=0;
    qreal scale() const;
    bool shelf() const;
    int columns() const;
    int visibleRows() const;
    int& selection();
    int selection() const { return selections_[int(page_)]; }
    void updateRows();
    void ensureSelection();
    void requestPictures();
    // Only navigation metadata is retained, never directory rows or pictures.
    struct Location {
        Page page;
        QString directory, query, filter, selectedPath;
        int selectedMember=-1, selected=0, first=0, toolbar=-1, tab=-1, toolbarReturn=0;
        bool folderChoice=false;
    };
    QVector<Location> history_;
    std::optional<Location> restoring_;
    Location location() const;
    void rememberLocation();
    void restoreLocation(const Location& location);
    void browse(const QString& path, bool remember=true);
    void enterKeyboard(bool path);
    void finishKeyboard();
    enum class KeyAction { Text, Backspace, Shift, AltGr, Language, Space, Clear, Done, Close };
    struct KeyboardKey { QString label, text; KeyAction action; int row; qreal x, width; };
    QVector<KeyboardKey> keyboardKeys_;
    void rebuildKeyboard();
    void keyboardEdited();
    void clearSearch();
    void closeKeyboard();
    QRect keyboardRect() const;
    QRect keyRect(int index) const;
    int layoutY(int units) const;
    int cardHeight() const;
    int rowStep() const;
    int contentBottom() const;
    QStringList toolbarLabels() const;
    QVector<int> toolbarActions() const;
    QVector<int> extraActions() const;
    int popupCount() const { return viewsOpen_?2:systemsOpen_?systemChoices_.size():extraActions().size(); }
    int popupRows() const;
    int actionGroupBreak() const { return !contextOpen_&&!systemsOpen_&&!viewsOpen_&&hasSelection()&&int(page_)<=int(Page::Favorites)?2:-1; }
    QVector<QRect> toolbarRects() const;
    QRect actionsRect() const;
    bool actionsOpen_=false,details_=false,systemsOpen_=false,contextOpen_=false,viewsOpen_=false;
    bool canOpenContext(int id) const;
    void startHold();
    void closeActions();
    void removeRecent();
    QStringList systemChoices_;
    int detailScroll_=0,detailMaxScroll_=0;
    int actionSelection_=0;
    QString entryName(const GameLibrary::Entry& entry) const;
    int focused() const;
    void focus(int id);
    int hit(const QPoint& pos) const;
    void activate(int id);
    void toggleFavorite();
    void editMedia();
    void configureMedia();
    void goBack();
};
