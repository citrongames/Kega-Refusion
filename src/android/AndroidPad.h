#pragma once
#include <QWidget>
#include <QPointer>
#include <array>
class QMenu;
class QEventPoint;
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
    bool editing() const { return editing_; }
    void finishEditing();
    void configureMenu(QMenu* menu);
signals:
    void openMenu();
    void importFinished(const QString& path);
    void audioFocus(bool available,bool duck);
    void rootBack();
    void editLayout();
    void documentChosen(QString uri, QString name, bool tree);
protected:
    bool eventFilter(QObject*,QEvent*) override;
    bool event(QEvent*) override;
    void paintEvent(QPaintEvent*) override;
private:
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
    bool physical_=false, importing_=false;
    unsigned touch_=0;
    QPointer<QObject> swipeTarget_;
    QPointF swipeStart_;
    bool swiping_=false,editing_=false;
    int dragId_=-1,dragGroup_=-1;
    QString profileKey_;
    std::array<QPointF,3> positions_{};
    void loadLayout();
    bool showButtons() const;
    void pointer(const QEventPoint&);
    void resetDevices();
};
