#pragma once
#include <QWidget>
#include <QImage>
#include <QElapsedTimer>
#include <QTimer>
#include "MenuGesture.h"
#include "input/ControllerType.h"
#include <QPointer>
#include <array>
class QMenu;
struct TouchFrame;
class InputManager;
class GameView;
class GamepadMenu;
class QSettings;
struct _SDL_Joystick;
class AndroidPad final : public QWidget {
    Q_OBJECT
public:
    AndroidPad(GameView*, InputManager*, GamepadMenu*, QSettings&);
    ~AndroidPad() override;
    void setPlaying(bool);
    void release();
    void chooseDocument(bool tree);
    static QString importDirectory();
    void receiveDocument(const QString& uri,const QString& name,bool tree);
    void setPanelWidth(int);
    void deviceEvent(int id,int control,int value,const QString& name);
    void systemBack();
    void gameTouch(int generation,const TouchFrame& frame);
    bool editing() const { return editing_; }
    void finishEditing();
    void configureMenu(QMenu* menu);
signals:
    void openMenu();
    void importFinished(const QString& path);
    void audioFocus(bool available,bool duck);
    void trimMemory(bool pressure);
    void rootBack();
    void editLayout();
    void documentChosen(QString uri, QString name, bool tree);
protected:
    bool eventFilter(QObject*,QEvent*) override;
    bool event(QEvent*) override;
private:
    void paintControls(QPainter&);
    // Eight keys, the pad disc, one rotatable arrow and the pause corner.
    std::array<std::array<QImage,2>,11> controls_;
    qreal cachedUnit_=0, cachedDpr_=0;
    int cachedOpacity_=-1;
    QFont cachedFont_;
    std::array<const char*,8> cachedLabels_{};
    struct Pad { _SDL_Joystick* stick=nullptr; int x=0,y=0; };
    QHash<int,Pad> devices_;
    GameView* view_;
    InputManager* input_;
    GamepadMenu* menu_;
    QSettings& settings_;
    int menuFinger_=-1, pointerFinger_=-1, wakeFinger_=-1, pointerPlayer_=-1;
    int panelWidth_=0, mode_=0, scale_=100, opacity_=80, corner_=0;
    QPointF menuPoint(const QPointF& point) const;
    QPointF lastPointer_;
    int buttonPlayer() const;
    ControllerType touchDevice() const;
    int tapButton_=-1;
    bool physical_=false, importing_=false;
    unsigned touch_=0;
    QPointer<QObject> swipeTarget_;
    MenuGesture gesture_;
    QElapsedTimer dragClock_;
    QTimer inertia_;
    QPointer<QWidget> glideTarget_;
    qreal velocity_=0, fraction_=0;
    bool stopTap_=false, shelfDrag_=false;
    bool scroll(QWidget* target,int pixels);
    void cancelGesture();
    bool editing_=false;
    int dragId_=-1,dragGroup_=-1;
    QString profileKey_;
    std::array<QPointF,3> positions_{};
    void loadLayout();
    bool autoHidden() const;
    bool showButtons() const;
    void pointer(int id,QPointF position,bool down,bool up);
    void syncPadArea();
    QRect nativeArea_;
    int generation_=0;
    void resetDevices();
};
