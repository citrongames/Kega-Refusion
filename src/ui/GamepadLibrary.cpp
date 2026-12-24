#include "GamepadLibrary.h"
#ifdef Q_OS_ANDROID
#include "android/AndroidPad.h"
#include <QGuiApplication>
#include <QInputMethod>
#include <QTimer>
#endif
#include "PackSettings.h"
#include <QScopeGuard>
#include "GamepadMenu.h"
#include "GamepadForm.h"
#include <QCoreApplication>
#include <QDialog>
#include <QFormLayout>
#include <QPushButton>
#include <QLineEdit>
#include <QDialogButtonBox>
#include "OsdPalette.h"
#include "SystemIcon.h"
#include "RegionFlags.h"
#include "i18n/Localization.h"
#include "core/RomArchive.h"
#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
namespace {
QString loc(const char* s){return Localization::text(QString::fromUtf8(s));}
// The empty tile invokes the file picker directly. Never put it in the ROM model.
constexpr int shortcutAction=100013;
constexpr const char* viewKeys[]{"library/views/recent","library/views/all","library/views/favorites"};
}
GamepadLibrary::GamepadLibrary(GamepadMenu* parent,QSettings& settings,const QString& dataPath)
    :QWidget(parent),menu_(parent),mediaRoot_(QDir(QCoreApplication::applicationDirPath()).filePath("library-media")),settings_(settings),catalog_(QDir(dataPath).filePath("library.json"),this) {
    setObjectName("gamepadLibrary");setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);
    recent_=settings_.value("recent/files").toStringList();favorites_=settings_.value("library/favorites").toStringList();roots_=settings_.value("library/folders").toStringList();
    for(int i=0;i<3;++i){
        const auto value=settings_.value(viewKeys[i]).toString();
        if(value==QLatin1String("covers"))views_[i]=View::Covers;
        else if(value==QLatin1String("list"))views_[i]=View::List;
    }
    directory_=settings_.value("files/lastDirectory",QDir::homePath()).toString();
    rebuild_.setSingleShot(true);rebuild_.setInterval(200);
    connect(&rebuild_,&QTimer::timeout,this,&GamepadLibrary::updateRows);
    messageExpiry_.setSingleShot(true);messageExpiry_.setInterval(4000);
    connect(&messageExpiry_,&QTimer::timeout,this,[this]{setMessage({});});
    hold_.setSingleShot(true);hold_.setInterval(500);
    connect(&hold_,&QTimer::timeout,this,[this]{
        if(!isVisible()||!isEnabled()||!pointerInside_)return;
        if(pressSource_==4 && pressed_>=0 && pressed_<rows_.size() && rows_[pressed_].directory){
            // A tap opens a folder. Holding it lets a touch user read its full path.
            focus(pressed_);cancelPress();return;
        }
        if(!canOpenContext(pressed_))return;
        if(pressSource_==4)focus(pressed_);
        if(pressed_!=focused())return;
        contextOpen_=actionsOpen_=true;systemsOpen_=viewsOpen_=false;actionSelection_=0;
        // Clear the original press: its release must not launch the game or
        // accept a newly opened action. The next press belongs to the popup.
        cancelPress();menu_->playSound(MenuSound::Confirm);update();
    });
    connect(&catalog_,&GameLibrary::changed,this,[this]{if(isVisible()&&!rebuild_.isActive())rebuild_.start(200);});
    connect(&catalog_,&GameLibrary::scanFinished,this,[this](bool cancelled,const QString& error,bool rescanned){
        if(!error.isEmpty())setMessage(Localization::text(error));
        else if(rescanned)setMessage(cancelled?loc("Поиск остановлен"):loc("Библиотека обновлена"));
        if(isVisible())updateRows();
    });
    connect(&catalog_,&GameLibrary::browserReady,this,[this](const QString& path,const QVector<GameLibrary::Entry>& batch,const QString& error){
        if(path!=directory_ || (page_!=Page::Files && page_!=Page::Archive))return;
        files_+=batch;if(!error.isEmpty())setMessage(Localization::text(error));
        if(!catalog_.browsing()) {
            if(!directory_.isEmpty())std::sort(files_.begin(),files_.end(),[](const auto& a,const auto& b){if(a.directory!=b.directory)return a.directory;return QString::localeAwareCompare(a.path,b.path)<0;});
            updateRows();
        } else if(!rebuild_.isActive())rebuild_.start(200);
    });
    connect(&catalog_,&GameLibrary::validated,this,[this](const QStringList& missing){
        if(missing.isEmpty())return;
        for(const auto& path:missing){recent_.removeAll(path);catalog_.remove(path);}
        settings_.setValue("recent/files",recent_);emit missingPaths(missing);if(isVisible())updateRows();
    });
    connect(&catalog_,&GameLibrary::imagesChanged,this,[this]{if(isVisible())update();});
    connect(&keyboardLayouts_,&GamepadKeyboardLayouts::changed,this,[this]{
        layout_=0;const auto& layouts=keyboardLayouts_.layouts();
        for(int i=0;i<layouts.size();++i)if(layouts[i].name==layoutName_){layout_=i;break;}
        layoutName_=layouts[layout_].name;
        if(keyboard_){cancelPress();rebuildKeyboard();update();}
    });
    hide();
}
void GamepadLibrary::open(){
    const auto previous=location();show();raise();setFocus();
    // An explicitly empty list must not resurrect a cache left behind when
    // the final folder was removed immediately before quitting.
    if(!roots_.isEmpty() || !settings_.contains("library/folders"))catalog_.load();
    configureMedia();catalog_.refreshImages();catalog_.validate(recent_);
    restoreLocation(previous);
}
void GamepadLibrary::openFilePicker(const QString& title,const QString& directory,const QStringList& suffixes,bool browseFiles){
    cancelPress();actionsOpen_=contextOpen_=viewsOpen_=systemsOpen_=false;keyboard_=false;pickerMode_=0;secret_=false;filePicker_=true;folderChoice_=false;pickerTitle_=title;pickerSuffixes_=suffixes;
    history_.clear();restoring_.reset();filter_.clear();query_.clear();first_=0;show();raise();setFocus();if(browseFiles)browse(directory,false);else{directory_=directory;page_=Page::Files;files_.clear();rows_.clear();}
}
void GamepadLibrary::setPickerMode(int mode,const QString& value,bool secret){
    pickerMode_=mode;outputName_=value;secret_=secret;folderChoice_=mode==2;
    if(mode==3){catalog_.stopTransient();files_.clear();rows_.clear();history_.clear();enterKeyboard(false);edit_=value;update();}
    else updateRows();
}
#ifdef Q_OS_ANDROID
void GamepadLibrary::trimImages(bool restore) {
    if (!restore) catalog_.refreshImages();
    if (!isVisible() || !restore) return;
    if (details_ && hasSelection()) catalog_.requestImages({rows_[selection()].path},false);
    else requestPictures();
    update();
}
void GamepadLibrary::addDocumentRoot(const QString& path) {
    if (!roots_.contains(path)) roots_.append(path);
    settings_.setValue("library/folders",roots_);
    catalog_.scan(roots_);
    selectPage(Page::All);
}
#endif
void GamepadLibrary::refresh(){if(isVisible())update();}
void GamepadLibrary::setRecent(const QStringList& paths){recent_=paths;if(isVisible())updateRows();}
void GamepadLibrary::setMessage(const QString& message){
    messageExpiry_.stop();message_=isVisible()?message:QString();
    if(!message_.isEmpty())messageExpiry_.start();
    if(isVisible())update();
}
qreal GamepadLibrary::scale()const{
    // Qt already accounts for Android display density. Bound the touch minimum
    // by the space for the five toolbar actions and the on-screen keyboard.
    const qreal minimum=menu_->touchInterface()?std::min({0.8,height()/510.0,width()/1020.0}):0.62;
    return std::clamp(std::min(width()/1100.0,height()/720.0),minimum,2.5);
}
int GamepadLibrary::layoutY(int units)const{
    const qreal s=scale();
    const bool compact=menu_->touchInterface() && height()<650*s;
    return int((units-(compact?44:0))*s);
}
int GamepadLibrary::rowStep()const{return std::max(1,int((menu_->touchInterface()?60:54)*scale()));}
int GamepadLibrary::cardHeight()const{
    // On touch screens the filename shares the status line. Otherwise
    // reserve a separate line below the cards, including on short windows.
    const int gap=menu_->touchInterface()?0:int(40*scale());
    return std::clamp(contentBottom()-layoutY(225)-gap,0,int(345*scale()));
}
GamepadLibrary::View GamepadLibrary::view(Page page)const{
    const int index=int(page);return index>=0&&index<3?views_[index]:View::List;
}
void GamepadLibrary::setView(View value){
    if(filePicker_||int(page_)>int(Page::Favorites)||view(page_)==value)return;
    views_[int(page_)]=value;
    settings_.setValue(viewKeys[int(page_)],value==View::Covers?QStringLiteral("covers"):QStringLiteral("list"));
    textScroll_.reset();descriptionScroll_.reset();
    ensureSelection();requestPictures();update();
}
bool GamepadLibrary::shelf()const{return !filePicker_&&view(page_)==View::Covers&&!keyboard_;}
int GamepadLibrary::columns()const{return shelf()?std::max(1,int((width()-56*scale())/(245*scale()))):1;}
int GamepadLibrary::contentBottom()const{return keyboard_?keyboardRect().top()-int(14*scale()):height()-int((menu_->showControlHints()?90:52)*scale());}
int GamepadLibrary::visibleRows()const{return shelf()?columns():std::max(1,(contentBottom()-layoutY(225))/rowStep());}
int& GamepadLibrary::selection(){return selections_[int(page_)];}
void GamepadLibrary::selectPage(Page page){
    textScroll_.reset();descriptionScroll_.reset();
    if(filePicker_&&page!=Page::Files)return;
    finishTouchScroll();
    if(page==Page::Folders){if(page_!=page)rememberLocation();}
    else{history_.clear();restoring_.reset();} // Root tabs start a new navigation branch.
    cancelPress();actionsOpen_=contextOpen_=viewsOpen_=systemsOpen_=false;tabFocus_=-1;keyboard_=false;page_=page;toolbar_=-1;first_=firstItem();rows_.clear();updateRows();
}
void GamepadLibrary::ensureSelection(){
    const int start=firstItem(), count=visibleRows();
    selection()=hasContent()?std::clamp(selection(),start,int(rows_.size())-1):0;
    first_=std::clamp(first_,start,std::max(start,int(rows_.size())-count));
    if(!scrolled_)first_=std::clamp(first_,selection()-count+1,selection());
    textScroll_.resetIfDifferent(quintptr(focused())+1);
    descriptionScroll_.resetIfDifferent(quintptr(focused())+1);
}
void GamepadLibrary::updateRows(){
    // Publish a stable list until the current press is released. Scanning keeps
    // running; coalesce its results instead of cancelling clicks every 200 ms.
    if(pressed_>=0||(actionsOpen_&&contextOpen_)){rowsPending_=true;update();return;}
    rowsPending_=false;rebuild_.stop();
    // Do not clamp a restored row/scroll position against an incomplete listing.
    if(restoring_ && (page_==Page::Files||page_==Page::Archive) && catalog_.browsing()){update();return;}
    const bool wasEmpty=rows_.isEmpty();
    const QString selected=hasSelection()?rows_[selection()].path+QString::number(rows_[selection()].member):QString();
    rows_.clear();
    if(page_==Page::Files||page_==Page::Archive){rows_=files_;if(page_==Page::Files&&folderChoice_)rows_.removeIf([](const auto& e){return !e.directory;});}
    else if(page_==Page::Folders){for(const auto& p:roots_)rows_.push_back({p,{},0,true,-1,{}});}
    else {
        const auto& catalog=catalog_.entries();
        if(page_==Page::All)rows_=catalog;
        else {
            const auto paths=page_==Page::Recent?recent_:favorites_;
            QHash<QString,const GameLibrary::Entry*> indexed;for(const auto& e:catalog)indexed.insert(GameLibrary::identity(e.path),&e);
            for(const auto& p:paths){auto* e=indexed.value(GameLibrary::identity(p));rows_.push_back(e?*e:GameLibrary::Entry{p,GameLibrary::systemFor(p),0,false,-1,{}});}
        }
        QSet<QString> uniquePaths;
        rows_.removeIf([&](const auto& e){const auto key=GameLibrary::identity(e.path);if(uniquePaths.contains(key))return true;uniquePaths.insert(key);return false;});
        rows_.removeIf([this](const auto& e){return (!query_.isEmpty()&&!QFileInfo(e.path).fileName().contains(query_,Qt::CaseInsensitive)&&!catalog_.media(e.path).name.contains(query_,Qt::CaseInsensitive))||(!filter_.isEmpty()&&e.system!=filter_);});
        if(page_!=Page::Recent) {
            QVector<QPair<QString,int>> order;order.reserve(rows_.size());
            for(int i=0;i<rows_.size();++i)order.push_back({entryName(rows_[i]).toCaseFolded(),i});
            std::stable_sort(order.begin(),order.end(),[](const auto& a,const auto& b){return a.first<b.first;});
            QVector<GameLibrary::Entry> sorted;sorted.reserve(rows_.size());for(const auto& item:order)sorted.push_back(std::move(rows_[item.second]));rows_.swap(sorted);
        }
    }
    if(filePicker_&&!query_.isEmpty())rows_.removeIf([this](const auto& e){return !e.directory&&!QFileInfo(e.path).fileName().contains(query_,Qt::CaseInsensitive);});
    if(page_==Page::Files&&!directory_.isEmpty()){
        QDir parent(directory_);const QString path=parent.cdUp()?parent.absolutePath():QString();
        rows_.prepend({path,{},0,true,-1,{},true});
    }
    if(wasEmpty&&!rows_.isEmpty()&&selection()<0)selection()=0;
    if(!selected.isEmpty())for(int i=0;i<rows_.size();++i)if(rows_[i].path+QString::number(rows_[i].member)==selected){selection()=i;break;}
    if(restoring_){
        const auto previous=*restoring_;restoring_.reset();
        selection()=previous.selected;first_=previous.first;toolbar_=previous.toolbar;tabFocus_=previous.tab;
        for(int i=0;i<rows_.size();++i)if(rows_[i].path==previous.selectedPath&&rows_[i].member==previous.selectedMember){selection()=i;break;}
    }
    if(actionsOpen_&&!systemsOpen_&&!viewsOpen_){
        if(!popupCount())closeActions();
        else if(actionSelection_>=popupCount()){actionSelection_=0;popupOffset_=-1;}
    }
    if(!hasContent()&&toolbar_<0&&tabFocus_<0)toolbar_=0;
    if(toolbar_==6&&!hasSearchClear())toolbar_=0;
    if(toolbar_>=0&&toolbar_!=6&&!toolbarActions().contains(toolbar_))toolbar_=toolbarActions().value(0,-1);
    ensureSelection();requestPictures();update();
}
void GamepadLibrary::requestPictures(){
    if(!isVisible()||filePicker_)return;
    QStringList paths;
    if(shelf())for(int i=std::max(0,first_);i<std::min(int(rows_.size()),first_+visibleRows()+int(scrolled_));++i)paths.push_back(rows_[i].path);
    else if(hasSelection()&&!rows_[selection()].directory)paths.push_back(rows_[selection()].path);
    catalog_.requestImages(paths,shelf());
}
QStringList GamepadLibrary::toolbarLabels()const {
    if(page_==Page::Files&&directory_.isEmpty())return {loc("Ввести путь…"),loc("Назад")};
    if(filePicker_&&pickerMode_==1)return {loc("Места…"),outputName_.isEmpty()?loc("Имя файла"):outputName_,loc("Сохранить")};
    if(filePicker_&&pickerMode_==2)return {loc("Места…"),loc("Выбрать эту папку")};
    if(filePicker_)return {loc("Места…"),loc("Найти…"),loc("Назад")};
    if(page_==Page::Files)return {loc("Места…"),folderChoice_?loc("Добавить эту папку"):loc("Папки библиотеки"),loc("Назад")};
    if(page_==Page::Archive)return {loc("Назад")};
    if(page_==Page::Folders)return {loc("Добавить папку"),loc("Убрать папку"),catalog_.busy()?loc("Остановить поиск"):loc("Обновить"),loc("Назад")};
    return {loc("Найти…"),filter_.isEmpty()?loc("Все системы"):filter_,loc("Открыть файл…"),loc("Папки"),(hasSelection()&&favorites_.contains(rows_[selection()].path)?loc("Убрать из избранного"):loc("Добавить в избранное")),loc("Меню"),{}, {},loc("Обложки и описания"),loc("Об игре"),loc("Убрать из недавних"),loc("Запустить"),loc("Вид")};
}
QVector<int> GamepadLibrary::toolbarActions()const {
    if(pickerMode_==3)return {};
    if(filePicker_&&pickerMode_==1&&!directory_.isEmpty())return {0,1,2};
    if(page_==Page::Archive)return {};
    if(page_==Page::Files)return directory_.isEmpty()?QVector<int>{0}:QVector<int>{0,1};
    if(page_==Page::Folders)return rows_.isEmpty()?QVector<int>{0}:QVector<int>{0,7};
    return {0,1,12,7,3};
}
QVector<int> GamepadLibrary::extraActions()const{
    if(!hasSelection())return page_==Page::Folders?QVector<int>{}:QVector<int>{2};
    if(contextOpen_){QVector<int> result{11,9,4};if(page_==Page::Recent)result.push_back(10);return result;}
    if(page_==Page::Folders)return {1,2};
    QVector<int> result{2,8,9,4};
    if(page_==Page::Recent)result.push_back(10);
    return result;
}
QVector<QRect> GamepadLibrary::toolbarRects()const {
    const auto actions=toolbarActions();const auto labels=toolbarLabels();const qreal s=scale();
    QFont f=font();f.setPixelSize(int(17*s));f.setBold(true);QFontMetrics fm(f);
    QVector<int> widths;int total=0;
    for(int id:actions){const auto name=id==7?loc("Действия"):labels.value(id);
        const bool dropdown=id==7||id==12||(id==1&&int(page_)<=int(Page::Favorites));
        int w=std::clamp(fm.horizontalAdvance(name)+int((dropdown?56:32)*s)+((id==1&&int(page_)<=int(Page::Favorites))?int(34*s):0),int(140*s),int(320*s));
        if(id==0&&int(page_)<=int(Page::Favorites))w=int(320*s);
        widths.push_back(w);total+=w;
    }
    const int gap=int(12*s),available=width()-int(56*s)-std::max(0,int(actions.size())-1)*gap;
    const qreal factor=total>available?qreal(available)/total:1;
    QVector<QRect> result;int x=int(28*s);
    for(int w:widths){const int scaled=int(w*factor);result.push_back(QRect(x,layoutY(124),scaled,int(44*s)));x+=scaled+gap;}
    return result;
}
int GamepadLibrary::popupRows()const{return std::min(popupCount(),std::max(1,int((height()-layoutY(270))/(50*scale()))));}
QRect GamepadLibrary::actionsRect()const {
    const qreal s=scale();const auto rects=toolbarRects();
    const int w=std::min(int(360*s),width()-int(56*s));
    if(contextOpen_){
        QRect selected;
        for(const auto& hit:hits_)if(hit.id==selection()){selected=hit.rect;break;}
        const int h=int((popupRows()*50+54)*s);
        const int x=std::clamp(selected.left(),int(28*s),width()-int(28*s)-w);
        const int bottom=std::max(0,height()-int(85*s)-h);
        const int y=std::clamp(selected.top()+int(30*s),std::min(layoutY(178),bottom),bottom);
        return QRect(x,y,w,h);
    }
    const int anchor=toolbarActions().indexOf(viewsOpen_?12:systemsOpen_?1:7);
    const int x=std::min(anchor<0?int(28*s):rects.value(anchor).left(),width()-int(28*s)-w);
    const int gap=actionGroupBreak()>=0?10:0;
    return QRect(x,layoutY(178),w,int((popupRows()*50+12+gap)*s));
}
QString GamepadLibrary::entryName(const GameLibrary::Entry& entry) const {
    if(entry.parent)return QStringLiteral("..");
    if(page_==Page::Files&&directory_.isEmpty()){
        const auto key=GameLibrary::identity(entry.path);
        if(key==GameLibrary::identity(QDir::homePath()))return loc("Домашняя папка");
        for(const auto& root:roots_)if(key==GameLibrary::identity(root))
            return loc("Папка библиотеки")+QStringLiteral(" — ")+QDir::toNativeSeparators(entry.path);
        return QDir::toNativeSeparators(entry.path);
    }
    if(page_==Page::Folders)return entry.path;
    if(entry.directory){const auto name=QFileInfo(entry.path).fileName();return QStringLiteral("[ ")+(name.isEmpty()?entry.path:name)+QStringLiteral(" ]");}
    return filePicker_?QFileInfo(entry.path).fileName():GameLibrary::title(entry);
}
bool GamepadLibrary::hasSearchClear()const{return !query_.isEmpty()&&(filePicker_||int(page_)<=int(Page::Favorites));}
bool GamepadLibrary::showShortcut()const{
    return !filePicker_ && !keyboard_
        && (page_==Page::Recent || page_==Page::All);
}
int GamepadLibrary::selectedItem()const{return selection()<0?shortcutAction:selection();}
int GamepadLibrary::focused()const{if(actionsOpen_)return 400000+actionSelection_;return keyboard_?200000+key_:tabFocus_>=0?300000+tabFocus_:toolbar_>=0?100000+toolbar_:selectedItem();}
void GamepadLibrary::focus(int id){finishTouchScroll();const int oldFocus=focused();const auto scrollFocus=qScopeGuard([&]{if(oldFocus!=focused()){textScroll_.reset();descriptionScroll_.reset();}});if(id<0)return;if(actionsOpen_){if(id>=400000&&id<400000+popupCount()){actionSelection_=id-400000;update();}return;}restoring_.reset();if(keyboard_){if(id>=200000&&id<200000+keyboardKeys_.size())key_=id-200000;}else if(id==shortcutAction&&showShortcut()){tabFocus_=toolbar_=-1;selection()=-1;ensureSelection();requestPictures();}else if(id>=300000&&id<300004){tabFocus_=id-300000;toolbar_=-1;}else if(id>=100000){tabFocus_=-1;toolbar_=id-100000;}else {tabFocus_=-1;toolbar_=-1;selection()=id;ensureSelection();requestPictures();}update();}
int GamepadLibrary::hit(const QPoint& pos)const{for(auto it=hits_.crbegin();it!=hits_.crend();++it)if(it->rect.contains(pos)&&(!actionsOpen_||it->id>=400000))return it->id;return -1;}
void GamepadLibrary::beginTouch(QPoint pos){
    menu_->usePointer();
    cancelPress();
    pressed_=hit(pos);
    pressSource_=4;
    pointerInside_=true;
    startHold();
    update();
}
void GamepadLibrary::tapTouch(QPoint pos){
    if(pressSource_!=4)return;
    const int id=pressed_;
    cancelPress();
    if(actionsOpen_&&id<0){closeActions();return;}
    if(id<0 || hit(pos)!=id)return;
    focus(id);
    activate(id);
}
void GamepadLibrary::finishTouchScroll(){
    popupOffset_=-1;
    if(!scrolled_)return;
    touchOffset_=0;
    scrolled_=false;
    first_=std::clamp(first_,firstItem(),std::max(firstItem(),int(rows_.size())-visibleRows()));
    if(hasContent())selection()=std::clamp(selection(),first_,std::min(first_+visibleRows()-1,int(rows_.size())-1));
    requestPictures();
    update();
}
bool GamepadLibrary::touchScroll(int pixels){
    if(!isVisible()||!isEnabled()||keyboard_)return false;
    cancelPress();
    if(details_){
        const int next=std::clamp(detailScroll_+pixels,0,detailMaxScroll_);
        if(next==detailScroll_)return false;
        detailScroll_=next;
    }else if(actionsOpen_){
        const int count=popupRows(),max=std::max(0,popupCount()-count);
        const int h=qMax(1,int(50*scale()));
        const int current=popupOffset_<0?std::clamp(actionSelection_-count/2,0,max)*h:popupOffset_;
        popupOffset_=std::clamp(current+pixels,0,max*h);
        if(popupOffset_==current)return false;
    }else{
        const int visible=visibleRows();
        const int step=std::max(1,shelf()?(width()-2*int(28*scale()))/visible:rowStep());
        const int limit=std::max(0,int(rows_.size())-firstItem()-visible)*step;
        const int current=(first_-firstItem())*step+touchOffset_;
        const int offset=std::clamp(current+pixels,0,limit);
        if(current==offset)return false;
        const bool changed=!scrolled_ || first_!=firstItem()+offset/step;
        scrolled_=true;
        first_=firstItem()+offset/step;
        touchOffset_=offset%step;
        if(changed && shelf())requestPictures();
    }
    update();
    return true;
}
void GamepadLibrary::cancelPress(){
    hold_.stop();
    if(pressed_>=0){pressed_=-1;pressSource_=0;pointerInside_=false;update();}
    // Release handlers activate the captured item before this queued rebuild.
    if(rowsPending_&&!rebuild_.isActive())rebuild_.start(0);
}
bool GamepadLibrary::canOpenContext(int id)const{
    return !filePicker_&&!keyboard_&&!details_&&!actionsOpen_&&int(page_)<=int(Page::Favorites)
        &&id>=0&&id<rows_.size()&&!rows_[id].directory;
}
void GamepadLibrary::startHold(){
    if(canOpenContext(pressed_) || (pressSource_==4 && !actionsOpen_ && !keyboard_ && !details_ &&
        pressed_>=0 && pressed_<rows_.size() && rows_[pressed_].directory && !rows_[pressed_].parent))
        hold_.start();
}
void GamepadLibrary::closeActions(){
    popupOffset_=-1;
    const bool context=contextOpen_;
    toolbar_=context?-1:viewsOpen_?12:systemsOpen_?1:7;tabFocus_=-1;
    actionsOpen_=systemsOpen_=contextOpen_=viewsOpen_=false;cancelPress();update();
}
void GamepadLibrary::removeRecent(){
    if(page_!=Page::Recent||!hasSelection())return;
    const auto path=rows_[selection()].path;
    recent_.removeAll(path);settings_.setValue("recent/files",recent_);
    emit recentRemoved(path);updateRows();
}
void GamepadLibrary::confirm(bool pressed,bool keyboard){
    finishTouchScroll();
    if(!isVisible()||!isEnabled())return;
    if(pressed){
        if(pressed_>=0&&pressSource_==(keyboard?2:3))return;
        menu_->useNavigation();cancelPress();pressed_=focused();pressSource_=keyboard?2:3;pointerInside_=true;startHold();update();
    }
    else if(pressSource_==(keyboard?2:3)){const int id=pressed_;const bool valid=id==focused();cancelPress();if(valid)activate(id);}
}
void GamepadLibrary::navigate(MenuNavigation nav){
    finishTouchScroll();
#ifdef Q_OS_ANDROID
    closeTouchEditor();
#endif
    if(!isVisible()||!isEnabled())return;
    if(details_){menu_->useNavigation();if(nav==MenuNavigation::Back||nav==MenuNavigation::Confirm)goBack();else if(nav==MenuNavigation::Up||nav==MenuNavigation::Down){detailScroll_=std::clamp(detailScroll_+(nav==MenuNavigation::Down?40:-40),0,detailMaxScroll_);update();}return;}
    menu_->useNavigation();cancelPress();
    const int oldFocus=focused();const Page oldPage=page_;
    const auto scrollFocus=qScopeGuard([&]{if(oldFocus!=focused()||oldPage!=page_){textScroll_.reset();descriptionScroll_.reset();}});
    auto navigationSound=qScopeGuard([&]{if(nav!=MenuNavigation::Back&&nav!=MenuNavigation::Confirm&&(oldFocus!=focused()||oldPage!=page_))menu_->playSound(MenuSound::Move);});
    if(nav==MenuNavigation::Back){goBack();return;}
    if(nav==MenuNavigation::Confirm){activate(focused());return;}
    if(actionsOpen_){
        const int count=popupCount();
        if(nav==MenuNavigation::Up)actionSelection_=(actionSelection_+count-1)%count;
        if(nav==MenuNavigation::Down)actionSelection_=(actionSelection_+1)%count;
        update();return;
    }
    restoring_.reset();
    if(keyboard_){
        if(keyboardKeys_.isEmpty())return;
        const auto current=keyboardKeys_[key_];
        if(nav==MenuNavigation::Left || nav==MenuNavigation::Right){
            QVector<int> row;for(int i=0;i<keyboardKeys_.size();++i)if(keyboardKeys_[i].row==current.row)row.push_back(i);
            key_=row[(row.indexOf(key_)+row.size()+(nav==MenuNavigation::Left?-1:1))%row.size()];
        }else if(nav==MenuNavigation::Up || nav==MenuNavigation::Down){
            const int target=(current.row+5+(nav==MenuNavigation::Up?-1:1))%5;
            const qreal x=current.x+current.width/2; qreal distance=100;
            for(int i=0;i<keyboardKeys_.size();++i){const auto& k=keyboardKeys_[i];if(k.row!=target)continue;
                const qreal delta=qAbs(k.x+k.width/2-x);if(delta<distance){distance=delta;key_=i;}}
        }
        update();return;
    }
    if(nav==MenuNavigation::Previous||nav==MenuNavigation::Next){if(filePicker_)return;selectPage(Page((std::min(2,int(page_))+(nav==MenuNavigation::Next?1:2))%3));return;}
    if(tabFocus_>=0){
        if(nav==MenuNavigation::Left||nav==MenuNavigation::Right){
            const int tab=filePicker_?3:(tabFocus_+(nav==MenuNavigation::Right?1:3))%4;
            if(tab<3)selectPage(Page(tab));
            tabFocus_=tab;toolbar_=-1;
        }else if(nav==MenuNavigation::Down){
            const int tab=tabFocus_;if(tab<3&&int(page_)!=tab)selectPage(Page(tab));
            tabFocus_=-1;toolbar_=toolbarActions().contains(toolbarReturn_)?toolbarReturn_:toolbarActions().value(0,-1);
        }
    }else if(toolbar_==6){
        if(nav==MenuNavigation::Up)toolbar_=toolbarReturn_;
        if(nav==MenuNavigation::Down&&hasContent())toolbar_=-1;
    }else if(toolbar_>=0){
        const auto actions=toolbarActions();const int count=actions.size(),index=actions.indexOf(toolbar_);
        if(count&&nav==MenuNavigation::Left)toolbar_=actions[(index+count-1)%count];
        if(count&&nav==MenuNavigation::Right)toolbar_=actions[(index+1)%count];
        if(nav==MenuNavigation::Up){toolbarReturn_=toolbar_;tabFocus_=filePicker_||int(page_)>2?3:int(page_);toolbar_=-1;}
        if(nav==MenuNavigation::Down){toolbarReturn_=toolbar_;if(hasSearchClear())toolbar_=6;else if(hasContent())toolbar_=-1;}
    }
    else {
        if(nav==MenuNavigation::Up){if(selection()<=firstItem()||shelf()){toolbar_=hasSearchClear()?6:toolbarActions().value(0,-1);if(toolbar_<0)tabFocus_=3;}else --selection();}
        if(nav==MenuNavigation::Down&&!shelf())selection()=std::min(selection()+1,int(rows_.size())-1);
        if(nav==MenuNavigation::Left){if(shelf())selection()=std::max(firstItem(),selection()-1);else {toolbar_=toolbarActions().value(0,-1);if(toolbar_<0)tabFocus_=3;}}
        if(nav==MenuNavigation::Right){if(shelf())selection()=std::min(selection()+1,int(rows_.size())-1);else {toolbar_=toolbarActions().value(toolbarActions().size()-1,-1);if(toolbar_<0)tabFocus_=3;}}
    }
    ensureSelection();requestPictures();update();
}
void GamepadLibrary::toggleFavorite(){
    if(filePicker_||!hasSelection()||rows_[selection()].directory||page_==Page::Archive)return;
    const auto path=rows_[selection()].path;
    if(favorites_.contains(path))favorites_.removeAll(path);else if(favorites_.size()<GameLibrary::MaxEntries)favorites_.push_back(path);
    settings_.setValue("library/favorites",favorites_);emit favoritesChanged();updateRows();
}
GamepadLibrary::Location GamepadLibrary::location() const {
    if(restoring_)return *restoring_;
    Location value;value.page=page_;value.directory=directory_;value.query=query_;value.filter=filter_;
    value.selected=selection();value.first=first_;value.toolbar=toolbar_;value.tab=tabFocus_;
    value.toolbarReturn=toolbarReturn_;value.folderChoice=folderChoice_;
    if(hasSelection()){value.selectedPath=rows_[selection()].path;value.selectedMember=rows_[selection()].member;}
    return value;
}
void GamepadLibrary::rememberLocation(){
    // Keep the entry screen even after unusually deep browsing.
    if(history_.size()==32){
        int discard=1;
        for(int i=1;i<history_.size();++i)if(history_[i].page==Page::Files||history_[i].page==Page::Archive){discard=i;break;}
        history_.removeAt(discard); // Preserve folder-management callers during deep descent too.
    }
    history_.push_back(location());restoring_.reset();
}
void GamepadLibrary::restoreLocation(const Location& saved){
    Location value=saved;
    if(value.page==Page::Files){value.selected=value.first=0;value.selectedPath.clear();value.selectedMember=-1;value.toolbar=value.tab=-1;}
    cancelPress();actionsOpen_=contextOpen_=viewsOpen_=systemsOpen_=false;rebuild_.stop();keyboard_=false;setMessage({});
    page_=value.page;directory_=value.directory;query_=value.query;filter_=value.filter;
    folderChoice_=value.folderChoice;toolbarReturn_=value.toolbarReturn;
    selection()=value.selected;first_=value.first;toolbar_=value.toolbar;tabFocus_=value.tab;
    rows_.clear();files_.clear();restoring_=value;
    if(page_==Page::Files){
        if(directory_.isEmpty())roots_=settings_.value("library/folders").toStringList();
        catalog_.browse(directory_,pickerSuffixes_,roots_);
    }
    else if(page_==Page::Archive)catalog_.browseArchive(directory_);
    updateRows();
}
void GamepadLibrary::browse(const QString& path,bool remember){
    const QString target=QDir::fromNativeSeparators(RomArchive::isArchive(path)?QFileInfo(path).absolutePath():path);
    if(remember && (page_!=Page::Files||target!=directory_))rememberLocation();
    restoring_.reset();rebuild_.stop();if(filePicker_)query_.clear();directory_=target;
    files_.clear();rows_.clear();page_=Page::Files;tabFocus_=-1;selection()=first_=0;toolbar_=-1;
    // Keep list focus while its first asynchronous batch has not arrived yet.
    restoring_=location();
    setMessage({});if(directory_.isEmpty())roots_=settings_.value("library/folders").toStringList();
    catalog_.browse(directory_,pickerSuffixes_,roots_);updateRows();
}
void GamepadLibrary::activateSelected(){activate(selectedItem());}
void GamepadLibrary::activate(int id){
    if(!isEnabled())return;
    if(id==100011){activate(selection());return;}
    if(id==300003){goBack();return;}
    if(id<0||(id<100000&&id>=rows_.size()))return;
    const bool returning=(id<int(rows_.size())&&rows_[id].parent)||(keyboard_&&id>=200000&&id<200000+keyboardKeys_.size()&&keyboardKeys_[id-200000].action==KeyAction::Close);
    const bool typing=keyboard_&&id>=200000&&id<200000+keyboardKeys_.size()&&keyboardKeys_[id-200000].action!=KeyAction::Done;
    if(id<400000)menu_->playSound(returning?MenuSound::Back:typing?MenuSound::Move:MenuSound::Confirm);
    if(id>=300000&&id<300003){if(filePicker_)return;selectPage(Page(id-300000));if(!showShortcut())toolbar_=0;return;}
    if(id>=400000){const int index=id-400000;if(!actionsOpen_||index>=popupCount())return;
        if(viewsOpen_){menu_->playSound(MenuSound::Confirm);closeActions();setView(View(index));return;}
        if(systemsOpen_){menu_->playSound(MenuSound::Confirm);filter_=systemChoices_.value(index);systemsOpen_=false;actionsOpen_=false;toolbar_=1;selection()=0;first_=firstItem();updateRows();return;}
        const int action=extraActions()[index];closeActions();activate(100000+action);return;}
    if(id==100007){if(extraActions().isEmpty())return;contextOpen_=viewsOpen_=false;systemsOpen_=false;actionsOpen_=true;actionSelection_=0;cancelPress();update();return;}
    if(id==100012&&!filePicker_&&int(page_)<=int(Page::Favorites)){
        contextOpen_=systemsOpen_=false;viewsOpen_=actionsOpen_=true;
        actionSelection_=int(view(page_));cancelPress();update();return;
    }
    if(id==100006){clearSearch();return;}
    if(keyboard_){
        if(id<200000||id>=200000+keyboardKeys_.size())return;
        const auto key=keyboardKeys_[id-200000];
        switch(key.action){
        case KeyAction::Done:finishKeyboard();return;
        case KeyAction::Close:closeKeyboard();return;
        case KeyAction::Backspace:edit_.chop(1);break;
        case KeyAction::Clear:edit_.clear();break;
        case KeyAction::Language:layout_=(layout_+1)%keyboardLayouts_.layouts().size();layoutName_=keyboardLayouts_.layouts()[layout_].name;altGr_=false;rebuildKeyboard();break;
        case KeyAction::AltGr:altGr_=!altGr_;rebuildKeyboard();break;
        case KeyAction::Shift:uppercase_=!uppercase_;rebuildKeyboard();break;
        case KeyAction::Space:if(edit_.size()<4096)edit_+=' ';break;
        case KeyAction::Text:if(edit_.size()+key.text.size()<=4096)edit_+=key.text;break;
        }
        keyboardEdited();return;
    }
    if(id>=100000){const int button=id-100000;
        if(page_==Page::Archive){goBack();return;}
        if(page_==Page::Files){
            if(directory_.isEmpty()){
                if(button==0)enterKeyboard(true);
                else if(button==1)goBack();
                return;
            }
            if(button==0)browse(QString());
            if(button==1&&filePicker_&&pickerMode_==2){if(!directory_.isEmpty())emit fileSelected(directory_);return;}
            if(button==2&&filePicker_&&pickerMode_==1){
                const QString name=outputName_.trimmed();
                if(name.isEmpty()||name=="."||name==".."||name.contains('/')||name.contains('\\')){setMessage(loc("Введите имя файла без пути."));return;}
                emit fileSelected(QDir(directory_).filePath(name));return;
            }
            if(button==1&&filePicker_){enterKeyboard(false);if(pickerMode_==1){edit_=outputName_;update();}return;}
            if(button==1){if(folderChoice_&&directory_.isEmpty())return;
            if(folderChoice_&&!directory_.isEmpty()){
                if(!roots_.contains(directory_))roots_.push_back(directory_);
                settings_.setValue("library/folders",roots_);
                // Skip nested directories, keeping the caller (All Games or Folders).
                while(!history_.isEmpty()&&history_.last().page==Page::Files)history_.removeLast();
                goBack();catalog_.scan(roots_);
            }else selectPage(Page::Folders);}
            if(button==2)goBack();
            return;
        }
        const bool addFolder=(page_==Page::Folders&&button==0)||(id==shortcutAction&&page_==Page::All);
        if(addFolder || id==shortcutAction || (page_!=Page::Folders&&button==2)){
#ifdef Q_OS_ANDROID
            emit chooseDocument(addFolder);
#else
            rememberLocation();
            folderChoice_=addFolder;
            browse(directory_,false);
#endif
            return;
        }
        if(page_==Page::Folders){
            if(button==1&&hasSelection()){roots_.removeAll(rows_[selection()].path);settings_.setValue("library/folders",roots_);updateRows();catalog_.scan(roots_);}
            if(button==2){if(catalog_.busy())catalog_.cancelScan();else catalog_.scan(roots_);}
            if(button==3)goBack();
            return;
        }
        if(button==0)enterKeyboard(false);
        if(button==1){contextOpen_=viewsOpen_=false;systemChoices_.clear();for(const auto& e:catalog_.entries())if(!systemChoices_.contains(e.system))systemChoices_.push_back(e.system);for(const auto& e:rows_)if(!systemChoices_.contains(e.system))systemChoices_.push_back(e.system);systemChoices_.removeAll(QString());systemChoices_.sort();systemChoices_.prepend(QString());systemsOpen_=actionsOpen_=true;actionSelection_=std::max(0,int(systemChoices_.indexOf(filter_)));update();}
        if(button==3)selectPage(Page::Folders);
        if(button==4)toggleFavorite();
        if(button==10)removeRecent();
        if(button==5)emit backRequested();
        if(button==8)editMedia();
        if(button==9&&hasSelection()&&!rows_[selection()].directory){details_=true;detailScroll_=0;toolbar_=-1;tabFocus_=3;catalog_.requestImages({rows_[selection()].path},false);update();}
        return;
    }
    if(id<0||id>=rows_.size())return;
    selection()=id;const auto entry=rows_[id];
    if(page_==Page::Folders){folderChoice_=false;browse(entry.path);return;}
    if(entry.directory){
        if(entry.parent){
            // Going up is not a new visit: discard the departed descendants,
            // retaining only ancestors and the caller outside the file browser.
            const QString target=GameLibrary::identity(entry.path);
            while(!history_.isEmpty()&&history_.last().page==Page::Files&&!history_.last().directory.isEmpty()){
                const auto previous=GameLibrary::identity(history_.last().directory);
                if(previous!=target&&target.startsWith(previous.endsWith('/')?previous:previous+'/'))break;
                history_.removeLast();if(previous==target)break;
            }
            browse(entry.path,false);
        }else browse(entry.path);
        return;
    }
    // Re-check at activation: a file may disappear after background validation.
    if(!QFileInfo(entry.path).isFile()){
        if(filePicker_){
            setMessage(loc("Файл больше недоступен. Выберите другой файл."));
            files_.removeIf([&](const auto& e){return e.path==entry.path;});updateRows();return;
        }
        setMessage(loc("Файл больше недоступен. Выберите другую игру."));
        recent_.removeAll(entry.path);files_.removeIf([&](const auto& e){return e.path==entry.path;});
        settings_.setValue("recent/files",recent_);
        emit missingPaths({entry.path});emit favoritesChanged();catalog_.remove(entry.path);updateRows();return;
    }
    if(filePicker_){if(pickerMode_==1){outputName_=QFileInfo(entry.path).fileName();toolbar_=2;update();}else emit fileSelected(entry.path);return;}
    if(RomArchive::isArchive(entry.path)&&entry.member<0){rememberLocation();directory_=entry.path;files_.clear();rows_.clear();page_=Page::Archive;selection()=0;toolbar_=0;catalog_.browseArchive(entry.path);updateRows();return;}
    emit openRequested(entry.path,entry.member,entry.memberName,entry.size);
}
void GamepadLibrary::goBack(){
    menu_->playSound(MenuSound::Back);cancelPress();
    if(details_){
        details_=false;detailScroll_=0;
        // Details focus their Back button; return to the game, not that header.
        focus(hasContent()?selectedItem():100000);
        return;
    }
    if(actionsOpen_){closeActions();return;}
    if(keyboard_){if(pickerMode_==3)emit backRequested();else closeKeyboard();return;}
    if(!history_.isEmpty()){restoreLocation(history_.takeLast());return;}
    emit backRequested();
}
QRect GamepadLibrary::keyboardRect() const {
    const int height=std::min(int(264*scale()),int(this->height()*0.48));
    return QRect(0,this->height()-height,width(),height);
}
QRect GamepadLibrary::keyRect(int index) const {
    const auto& key=keyboardKeys_[index];const auto panel=keyboardRect();const qreal s=scale();
    const qreal unit=(width()-56*s)/15.0, row=(panel.height()-20*s)/5.0;
    return QRect(int(28*s+key.x*unit),int(panel.top()+10*s+key.row*row),int(key.width*unit-4*s),int(row-4*s));
}
void GamepadLibrary::rebuildKeyboard(){
    keyboardKeys_.clear();
    const auto& layout=keyboardLayouts_.layouts()[layout_];
    const auto& level=altGr_?(uppercase_?layout.shiftAltGr:layout.altGr):(uppercase_?layout.shift:layout.normal);
    auto characters=[&](int first,int count,int row,qreal x){for(int i=first;i<first+count;++i){
        const auto mapped=level.value(i);const auto value=mapped.isEmpty()?layout.normal.value(i):mapped;
        keyboardKeys_.push_back({value,value,KeyAction::Text,row,x++,1});
    }};
    auto action=[&](const QString& label,KeyAction type,int row,qreal x,qreal width){keyboardKeys_.push_back({label,{},type,row,x,width});};
    characters(0,13,0,0);
    action(loc("Стереть"),KeyAction::Backspace,0,13,2);
    characters(13,13,1,0.75);
    characters(26,11,2,1.25);
    action(QStringLiteral("Enter"),KeyAction::Done,2,12.25,2.75);
    action(QStringLiteral("Shift"),KeyAction::Shift,3,0,1.25);
    characters(47,1,3,1.25); // ISO's extra key (e.g. < > on German keyboards).
    characters(37,10,3,2.25);
    action(QStringLiteral("Shift"),KeyAction::Shift,3,12.25,2.75);
    action(layout.name,KeyAction::Language,4,0,2.25);
    bool hasAltGr=false;for(int i=0;i<layout.altGr.size();++i)if(!layout.altGr[i].isEmpty()&&layout.altGr[i]!=layout.normal.value(i)){hasAltGr=true;break;}
    if(hasAltGr)action(QStringLiteral("AltGr"),KeyAction::AltGr,4,2.25,1.5);
    action(loc("Пробел"),KeyAction::Space,4,hasAltGr?3.75:2.25,hasAltGr?5:6.5);
    action(loc("Очистить"),KeyAction::Clear,4,8.75,3);
    action(loc("Закрыть"),KeyAction::Close,4,11.75,3.25);
    key_=std::clamp(key_,0,int(keyboardKeys_.size())-1);
}
void GamepadLibrary::keyboardEdited(){
    if(pickerMode_==3||(pickerMode_==1&&!pathKeyboard_)){update();return;}
    if(!pathKeyboard_ && query_!=edit_.trimmed()){
        query_=edit_.trimmed();selection()=0;first_=firstItem();updateRows();
    }else update();
}
void GamepadLibrary::clearSearch(){
    cancelPress();tabFocus_=-1;query_.clear();if(keyboard_&&!pathKeyboard_)edit_.clear();toolbar_=0;selection()=0;first_=firstItem();updateRows();
}
#ifdef Q_OS_ANDROID
void GamepadLibrary::positionTouchEditor(){
    if(!touchEditor_)return;
    const auto s=scale();
    const int margin=qRound(28*s);
    touchEditor_->setGeometry(margin,layoutY(124),width()-2*margin,qMax(38,qRound(44*s)));
}
void GamepadLibrary::openTouchEditor(){
    if(!isVisible() || !keyboard_ || menu_->cursor().shape()==Qt::BlankCursor)return;
    if(!touchEditor_){
        touchEditor_=new QLineEdit(this);
        touchEditor_->setProperty("kegaTouchEditor",true);
        touchEditor_->setMaxLength(4096);
        touchEditor_->setClearButtonEnabled(true);
        connect(touchEditor_,&QLineEdit::textEdited,this,[this](const QString& text){
            edit_=text;
            keyboardEdited();
        });
        connect(touchEditor_,&QLineEdit::returnPressed,this,[this]{
            if(keyboard_)finishKeyboard();
        });
    }
    touchEditor_->setEchoMode(secret_?QLineEdit::Password:QLineEdit::Normal);
    touchEditor_->setInputMethodHints(secret_?(Qt::ImhHiddenText|Qt::ImhSensitiveData|Qt::ImhNoPredictiveText)
                                               :Qt::ImhNoAutoUppercase);
    touchEditor_->setStyleSheet(menu_->darkTheme()?
        "QLineEdit{background:#15232c;color:white;border:2px solid #6beffa;border-radius:6px;padding:4px}":
        "QLineEdit{background:white;color:#172733;border:2px solid #006c79;border-radius:6px;padding:4px}");
    touchEditor_->setText(edit_);
    positionTouchEditor();
    touchEditor_->show();
    touchEditor_->raise();
    touchEditor_->setFocus(Qt::MouseFocusReason);
    QGuiApplication::inputMethod()->show();
}
void GamepadLibrary::closeTouchEditor(){
    if(!touchEditor_||touchEditor_->isHidden())return;
    if(touchEditor_->hasFocus())QGuiApplication::inputMethod()->hide();
    touchEditor_->hide();
    touchEditor_->clear();
    if(isVisible())setFocus();
}
#endif
void GamepadLibrary::enterKeyboard(bool path){
#ifdef Q_OS_ANDROID
    // Picker mode and initial text are assigned by the caller after entry.
    QTimer::singleShot(0,this,&GamepadLibrary::openTouchEditor);
#endif
    tabFocus_=-1;keyboard_=true;pathKeyboard_=path;edit_=path?(directory_.isEmpty()&&!history_.isEmpty()?history_.last().directory:directory_):query_;key_=14;rebuildKeyboard();keyboardLayouts_.refresh();cancelPress();ensureSelection();requestPictures();update();
}
void GamepadLibrary::closeKeyboard(){
#ifdef Q_OS_ANDROID
    closeTouchEditor();
#endif
    if(pickerMode_==3){emit backRequested();return;}keyboard_=false;cancelPress();
    // With no matches, keep the search and its Clear action within reach.
    toolbar_=rows_.isEmpty()?0:-1;
    if(first_==0)first_=firstItem();
    ensureSelection();requestPictures();update();}
void GamepadLibrary::finishKeyboard(){
    if(pickerMode_==3){emit fileSelected(edit_);return;}
    if(pickerMode_==1&&!pathKeyboard_){outputName_=edit_.trimmed();closeKeyboard();toolbar_=2;update();return;}
    keyboardEdited();closeKeyboard();if(pathKeyboard_)browse(edit_.trimmed());
}
bool GamepadLibrary::handleKey(QKeyEvent* event){
    if(event->type()==QEvent::KeyPress){menu_->useKeyboard();menu_->useNavigation();}
    if(keyboard_&&event->type()==QEvent::KeyPress){
        if(event->key()==Qt::Key_Return||event->key()==Qt::Key_Enter){menu_->playSound(MenuSound::Confirm);finishKeyboard();return true;}
        if(event->key()==Qt::Key_Backspace){edit_.chop(1);keyboardEdited();return true;}
        if(!event->text().isEmpty()&&event->text()[0].isPrint()&&!(event->modifiers()&(Qt::ControlModifier|Qt::AltModifier))){if(edit_.size()+event->text().size()<=4096)edit_+=event->text();keyboardEdited();return true;}
    }
    const int action=menu_->keyNavigation(*event);
    if(action==int(MenuNavigation::Confirm)||(event->type()==QEvent::KeyRelease&&event->key()==keyboardConfirmKey_)){
        if(!event->isAutoRepeat()){keyboardConfirmKey_=event->type()==QEvent::KeyPress?event->key():0;confirm(event->type()==QEvent::KeyPress,true);}return true;
    }
    if(event->type()==QEvent::KeyPress&&action>=0&&(!event->isAutoRepeat()||action<4))navigate(MenuNavigation(action));
    else if(action<0&&event->type()==QEvent::KeyPress&&event->key()==Qt::Key_F&&!event->isAutoRepeat()&&!filePicker_&&event->modifiers()==Qt::NoModifier)toggleFavorite();
    return true;
}
void GamepadLibrary::mouseMoveEvent(QMouseEvent* e){if(!menu_->pointerMoved(e->globalPosition().toPoint()))return;const int id=hit(e->position().toPoint());if(pressSource_==1){pointerInside_=id==pressed_;if(!pointerInside_)hold_.stop();update();}else if(id>=0){const int old=focused();cancelPress();focus(id);if(old!=focused())menu_->playSound(MenuSound::Move);}}
void GamepadLibrary::mousePressEvent(QMouseEvent* e){menu_->usePointer();if(e->button()!=Qt::LeftButton)return;
    if(actionsOpen_&&hit(e->position().toPoint())<0){closeActions();return;}
    cancelPress();pressed_=hit(e->position().toPoint());pressSource_=1;pointerInside_=true;focus(pressed_);startHold();update();}
void GamepadLibrary::mouseReleaseEvent(QMouseEvent* e){if(e->button()!=Qt::LeftButton||pressSource_!=1)return;const int id=pressed_;const bool valid=id>=0&&id==hit(e->position().toPoint());cancelPress();if(valid)activate(id);}
void GamepadLibrary::wheelEvent(QWheelEvent* e){cancelPress();const int delta=e->angleDelta().y()>0?-1:1;if(details_){detailScroll_=std::clamp(detailScroll_+delta*60,0,detailMaxScroll_);update();e->accept();return;}if(!keyboard_&&!actionsOpen_&&hasContent()){tabFocus_=-1;toolbar_=-1;const int old=selection();selection()=std::clamp(selection()+delta,firstItem(),int(rows_.size())-1);if(old!=selection())menu_->playSound(MenuSound::Move);ensureSelection();requestPictures();update();}menu_->usePointer();e->accept();}
void GamepadLibrary::hideEvent(QHideEvent*){
    finishTouchScroll();
#ifdef Q_OS_ANDROID
    closeTouchEditor();
    if (menu_->usesGameSurface()) menu_->update();
#endif
    setMessage({});actionsOpen_=contextOpen_=viewsOpen_=systemsOpen_=false;details_=false;cancelPress();keyboard_=false;rebuild_.stop();catalog_.stopTransient();if(filePicker_){history_.clear();restoring_.reset();files_.clear();rows_.clear();hits_.clear();}}
void GamepadLibrary::resizeEvent(QResizeEvent*){
    finishTouchScroll();
#ifdef Q_OS_ANDROID
    positionTouchEditor();
#endif
    cancelPress();ensureSelection();requestPictures();}
#ifdef Q_OS_ANDROID
void GamepadLibrary::update() {
    if (menu_->usesGameSurface()) {
        if (isVisible()) menu_->update();
    } else QWidget::update();
}
#endif
void GamepadLibrary::paintEvent(QPaintEvent*){
#ifdef Q_OS_ANDROID
    if (menu_->usesGameSurface()) { update(); return; }
#endif
    QPainter painter(this);
    paintPage(painter);
}
void GamepadLibrary::paintPage(QPainter& p){
    textScroll_.beginPaint();descriptionScroll_.beginPaint();pathScroll_.beginPaint();
    const auto scrollPaint=qScopeGuard([this]{textScroll_.endPaint();descriptionScroll_.endPaint();pathScroll_.endPaint();});
    p.setRenderHint(QPainter::Antialiasing);p.setRenderHint(QPainter::SmoothPixmapTransform);hits_.clear();
    const bool dark=menu_->darkTheme();QColor bg=dark?OsdPalette::panel():QColor(245,248,251);bg.setAlpha(255);
    const QColor text=dark?OsdPalette::text():QColor(23,39,55),muted=dark?OsdPalette::secondaryText():QColor(84,105,126),accent=dark?OsdPalette::accent():OsdPalette::lightAccent();
    const QColor highlight=dark?QColor(36,61,68):QColor(216,239,242),pressed=dark?QColor(52,100,110):QColor(174,222,230);
    const QColor retainedFill=dark?QColor(38,47,59):QColor(225,232,240);
    const QColor retainedBorder=dark?QColor(105,124,145):QColor(118,135,152);
    const bool gameFocus=!keyboard_&&!actionsOpen_&&tabFocus_<0&&toolbar_<0;
    p.fillRect(rect(),bg);const qreal s=scale();const int margin=int(28*s);
    auto font=[&](int size,bool bold=false){QFont f=this->font();f.setPixelSize(int(size*s));f.setBold(bold);p.setFont(f);};
    auto label=[&](QRect r,const QString& t,QColor c,bool wrap=false,int id=-1){
        if(id>=0 && textScroll_.draw(p,r,t,c,id==focused()&&!details_&&(!scrolled_||id>=100000),quintptr(id)+1))return;
        p.setPen(c);p.drawText(r,Qt::AlignVCenter|Qt::AlignLeft|(wrap?Qt::TextWordWrap:0),wrap?t:p.fontMetrics().elidedText(t,Qt::ElideRight,r.width()));};
    auto box=[&](QRect r,int id,const QString& t,bool selected=false,bool dropdown=false,bool retained=false){hits_.push_back({r,id});const bool down=pressed_==id&&pointerInside_;p.setBrush(down?pressed:selected?highlight:retained?retainedFill:bg);p.setPen(QPen(selected||down?accent:retained?retainedBorder:OsdPalette::border(),selected||retained?2:1));p.drawRoundedRect(r.adjusted(1,1,-1,-1),6*s,6*s);label(r.adjusted(int(12*s),0,-int((dropdown?34:9)*s),0),t,text,false,id);
        if(dropdown){p.setPen(QPen(text,2*s));const QPointF c(r.right()-19*s,r.center().y());p.drawLine(c+QPointF(-5*s,-3*s),c+QPointF(0,3*s));p.drawLine(c+QPointF(0,3*s),c+QPointF(5*s,-3*s));}
    };
    auto verticalHints=[&](const QRect& area,bool up,bool down,qreal gap){
        if(!area.isValid() || (!up && !down))return;
        p.save();
        // Decorative hints outside the content clip, with no focus or hit targets.
        p.setPen(QPen(muted,2*s,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        const qreal arrowX=area.center().x();
        if(up){
            const qreal y=area.top()-gap;
            p.drawPolyline(QPolygonF{QPointF(arrowX-7*s,y+3*s),QPointF(arrowX,y-3*s),QPointF(arrowX+7*s,y+3*s)});
        }
        if(down){
            const qreal y=area.bottom()+gap;
            p.drawPolyline(QPolygonF{QPointF(arrowX-7*s,y-3*s),QPointF(arrowX,y+3*s),QPointF(arrowX+7*s,y-3*s)});
        }
        p.restore();
    };
    if(details_&&hasSelection()){
        const auto& entry=rows_[selection()];const auto metadata=catalog_.media(entry.path);
        font(20,true);box(QRect(margin,int(24*s),int(150*s),int(48*s)),300003,loc("Назад"),true);
        font(24,true);label(QRect(margin,int(90*s),width()-2*margin,int(80*s)),metadata.name.isEmpty()?entryName(entry):metadata.name,text,true);
        const int top=int(182*s),available=height()-top-int((menu_->showControlHints()?65:28)*s);
        const auto* image=catalog_.image(entry.path);
        const QSize bounds(int((width()-3*margin)*.48),std::max(1,available));
        const auto size=image&&!image->isNull()?image->size().scaled(bounds,Qt::KeepAspectRatio):QSize();
        if(!size.isEmpty())p.drawImage(QRect(QPoint(margin,top),size),*image);
        const int left=size.isEmpty()?margin:2*margin+size.width();
        font(18);const QRect body(left,top,width()-left-margin,available);
        QStringList facts{entry.system};
        if(!metadata.year.isEmpty())facts<<loc("Год: %1").arg(metadata.year);
        if(!metadata.developer.isEmpty())facts<<loc("Разработчик: %1").arg(metadata.developer);
        if(!metadata.publisher.isEmpty())facts<<loc("Издатель: %1").arg(metadata.publisher);
        if(!metadata.genre.isEmpty())facts<<loc("Жанр: %1").arg(metadata.genre);
        if(!metadata.region.isEmpty())facts<<loc("Регион: %1").arg(metadata.region);
        if(!metadata.players.isEmpty())facts<<loc("Игроков: %1").arg(metadata.players);
        const QString description=facts.join('\n')+"\n\n"+(metadata.description.isEmpty()?loc("Описание отсутствует"):metadata.description);
        const int textHeight=p.fontMetrics().boundingRect(QRect(0,0,body.width(),100000),Qt::TextWordWrap,description).height();
        detailMaxScroll_=std::max(0,textHeight-body.height());detailScroll_=std::clamp(detailScroll_,0,detailMaxScroll_);
        p.save();p.setClipRect(body);p.setPen(text);p.drawText(QRect(body.x(),body.y()-detailScroll_,body.width(),std::max(body.height(),textHeight)),Qt::TextWordWrap|Qt::AlignTop,description);p.restore();
        verticalHints(body,detailScroll_>0,detailScroll_<detailMaxScroll_,11*s);
        if(menu_->showControlHints()){
            font(16);label(QRect(margin,height()-int(45*s),width()-2*margin,int(32*s)),
                           loc("Вверх / вниз — прокрутка    %1 — назад").arg(menu_->backLabel()),muted);
        }
        return;
    }
    if(layoutY(17)>=0){font(16,true);label(QRect(margin,layoutY(17),width()-margin*2,int(30*s)),"KEGA REFUSION",accent);}
    const QRect back(margin,layoutY(60),int(132*s),int(47*s));hits_.push_back({back,300003});
    const bool backSelected=!keyboard_&&tabFocus_==3;
    if(backSelected||pressed_==300003)p.fillRect(back,pressed_==300003&&pointerInside_?pressed:highlight);
    p.setPen(QPen(backSelected?accent:text,2*s));const QPointF arrow(back.x()+13*s,back.center().y());
    p.drawLine(arrow+QPointF(7*s,-6*s),arrow);p.drawLine(arrow,arrow+QPointF(7*s,6*s));p.drawLine(arrow,arrow+QPointF(18*s,0));
    font(18,true);label(back.adjusted(int(39*s),0,0,0),loc("Назад"),backSelected?accent:text);
    font(23,true);const QStringList tabs{loc("Недавние игры"),loc("Все игры"),loc("Избранное")};
    const int start=back.right()+int(24*s),tabWidth=std::min(int(240*s),(width()-margin-start)/3);
    if(filePicker_)label(QRect(start,layoutY(60),width()-margin-start,int(47*s)),pickerTitle_,text);
    else for(int i=0;i<3;++i){
        const QRect tab(start+i*tabWidth,layoutY(60),tabWidth-8,int(47*s));hits_.push_back({tab,300000+i});
        const bool selected=!keyboard_&&tabFocus_==i,down=pressed_==300000+i&&pointerInside_;
        if(selected||down)p.fillRect(tab,down?pressed:highlight);
        label(tab.adjusted(int(8*s),0,-int(4*s),0),tabs[i],int(page_)==i||selected?accent:text,false,300000+i);
        if(int(page_)==i)p.fillRect(QRect(tab.x()+int(8*s),tab.bottom()-int(4*s),tab.width()-int(16*s),int(3*s)),accent);
    }
    const auto labels=toolbarLabels();const auto actions=toolbarActions();const auto rects=toolbarRects();font(17,true);
    if(keyboard_){
        font(21);box(QRect(margin,layoutY(124),width()-2*margin,int(44*s)),-1,
            (pickerMode_==3?pickerTitle_:pathKeyboard_?loc("Путь к папке"):pickerMode_==1?loc("Имя файла"):filePicker_?loc("Поиск файлов"):loc("Поиск игр"))+QStringLiteral(": ")+(secret_?QString(edit_.size(),QChar(0x2022)):edit_)+QStringLiteral(" |"),true);
    }else for(int i=0;i<actions.size();++i){
        const int id=actions[i];const bool system=id==1&&int(page_)<=int(Page::Favorites);
        box(rects[i],100000+id,system?QString():id==7?loc("Действия"):labels[id],toolbar_==id,id==7||id==12||system);
        if(system){
            SystemIcon::draw(p,QRectF(rects[i].x()+10*s,rects[i].center().y()-14*s,28*s,28*s),filter_,text);
            label(rects[i].adjusted(int(46*s),0,-int(34*s),0),labels[id],text,false,100000+id);
        }
    }
    font(16);QString info;
    if(page_==Page::Files||page_==Page::Archive)info=directory_.isEmpty()?loc("Места"):QDir::toNativeSeparators(directory_);
    else if(page_==Page::Folders)info=loc("Сканируются только выбранные папки");
    else info=loc("Игр: %1").arg(rows_.size());
    if(catalog_.busy()||catalog_.browsing())info+="  ·  "+loc("Поиск…");
    const int y=layoutY(225), bottom=contentBottom(), listWidth=int((width()-3*margin)*.64);
    const bool preview=!shelf() && !keyboard_ && !filePicker_ && hasSelection()
                       && !rows_[selection()].directory && int(page_)<=int(Page::Favorites);
    const int infoLimit=preview?listWidth:width()-2*margin;
    const bool clearVisible=hasSearchClear();
    const int infoWidth=clearVisible?std::min(p.fontMetrics().horizontalAdvance(info)+int(18*s),infoLimit/2):infoLimit;
    const QRect infoRect(margin,layoutY(179),infoWidth,int(30*s));
    const bool pathVisible=(page_==Page::Files || page_==Page::Archive) && !directory_.isEmpty();
    if(!pathScroll_.draw(p,infoRect,info,muted,pathVisible && !keyboard_ && !actionsOpen_,1))
        label(infoRect,info,muted);
    if(clearVisible){
        // The query itself is the clear action, immediately below the toolbar.
        const int x=margin+infoWidth, available=infoLimit-infoWidth;
        font(17,true);
        const int w=std::min(available,p.fontMetrics().horizontalAdvance(query_)+int(52*s));
        const QRect chip(x,layoutY(176),w,int(35*s));
        box(chip,100006,{},!keyboard_&&toolbar_==6&&tabFocus_<0);
        label(chip.adjusted(int(12*s),0,-int(35*s),0),query_,text);
        const QPointF c(chip.right()-17*s,chip.center().y());
        p.setPen(QPen(text,2*s));
        p.drawLine(c+QPointF(-4*s,-4*s),c+QPointF(4*s,4*s));
        p.drawLine(c+QPointF(-4*s,4*s),c+QPointF(4*s,-4*s));
    }
    auto gameTitle=[&](QRect area,const QString& name,int id){
        if(id>=0 && textScroll_.draw(p,area,name,text,id==focused()&&!scrolled_,quintptr(id)+1))return;
        // Limit static titles to two complete lines. Let the last line elide
        // instead of centering an overlong paragraph across the console label.
        const auto fm=p.fontMetrics();
        if(area.height()<2*fm.lineSpacing() || fm.horizontalAdvance(name)<=area.width()){
            label(area,name,text);
            return;
        }
        QTextLayout title(name,p.font());
        QTextOption wrap;wrap.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        title.setTextOption(wrap);
        title.beginLayout();
        auto first=title.createLine();
        first.setLineWidth(area.width());
        const int split=first.textLength();
        title.endLayout();
        const int h=fm.lineSpacing();
        area.setTop(area.top()+(area.height()-2*h)/2);
        area.setHeight(h);
        label(area,name.left(split).trimmed(),text);
        label(area.translated(0,h),name.mid(split).trimmed(),text);
    };
    auto picture=[&](QRect r,const GameLibrary::Entry& e){
        p.fillRect(r,dark?QColor(27,36,47):QColor(224,231,237));
        const auto* image=catalog_.image(e.path);
        if(image&&!image->isNull()){
            const QSize size=image->size().scaled(r.size(),Qt::KeepAspectRatio);p.drawImage(QRect(r.center()-QPoint(size.width()/2,size.height()/2),size),*image);
        }else {
            SystemIcon::draw(p,QRectF(r.center().x()-44*s,r.center().y()-44*s,88*s,88*s),e.system,muted);
        }
    };
    auto favoriteStar=[&](QPointF center,bool badge){
        p.save();
        if(badge){p.setPen(Qt::NoPen);p.setBrush(bg);p.drawEllipse(center,16*s,16*s);}
        static const QPainterPath star=[] {
            QPainterPath path;
            for(int i=0;i<10;++i){
                const qreal angle=(i*36-90)*3.14159265358979323846/180;
                const qreal radius=i%2?5:12;
                const QPointF point(std::cos(angle)*radius,std::sin(angle)*radius);
                if(i==0)path.moveTo(point);else path.lineTo(point);
            }
            path.closeSubpath();return path;
        }();
        p.translate(center);p.scale(s,s);
        p.setPen(Qt::NoPen);p.setBrush(accent);p.drawPath(star);p.restore();
    };
    // Anchor cover badges at the left edge, list badges at the right edge.
    // Return the occupied width so long names scroll clear of both badges.
    auto regionFlags=[&](const GameLibrary::Entry& entry,QPointF anchor,bool cover)->qreal{
        if(filePicker_||int(page_)>int(Page::Favorites)||entry.directory)return 0;
        const auto region=catalog_.media(entry.path).region;
        const auto flags=RegionFlags::parse(region);
        if(flags.first==RegionFlags::Id::None)return 0;
        const int count=flags.second==RegionFlags::Id::None?1:2;
        const qreal w=30*s,h=20*s,gap=4*s,total=count*w+(count-1)*gap;
        const qreal x=cover?anchor.x():anchor.x()-total;
        const QRectF target(x,anchor.y()-h/2,w,h);
        p.save();
        if(cover){
            p.setPen(Qt::NoPen);p.setBrush(bg);
            p.drawRoundedRect(QRectF(x-5*s,target.top()-5*s,total+10*s,h+10*s),6*s,6*s);
        }
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(target,RegionFlags::icon(flags.first));
        if(count==2)p.drawImage(target.translated(w+gap,0),RegionFlags::icon(flags.second));
        p.restore();
        return total+10*s;
    };
    const int rowHeight=rowStep(),count=visibleRows();
    // Keep the bottom hint fixed as partial rows slide past both edges.
    const QRect listArea(margin,y,listWidth,std::min(count*rowHeight,bottom-y));
    // Let the preview use the space alongside the game count and status line.
    const int panelTop=preview?layoutY(184):y;
    const int panelBottom=preview?height()-int((menu_->showControlHints()?54:18)*s):bottom;
    p.save();p.setClipRect(QRect(0,panelTop,width(),std::max(0,panelBottom-panelTop)));
    const auto drawShortcut=[&](const QRect& tile){
        const bool cover=shelf(), active=!scrolled_&&gameFocus&&selection()<0;
        box(tile,shortcutAction,{},active,false,!scrolled_&&!gameFocus&&selection()<0);
        hits_.last().rect=tile.intersected(p.clipBoundingRect().toRect());
        const int caption=cover?int((menu_->touchInterface()?76:100)*s):0;
        const auto center=cover?tile.adjusted(0,0,0,-caption).center():QPoint(tile.x()+int(29*s),tile.center().y());
        const qreal radius=(cover?28:11)*s;
        p.setPen(QPen(active?accent:muted,(cover?5:3)*s,Qt::SolidLine,Qt::RoundCap));
        p.drawLine(QPointF(center)+QPointF(-radius,0),QPointF(center)+QPointF(radius,0));
        p.drawLine(QPointF(center)+QPointF(0,-radius),QPointF(center)+QPointF(0,radius));
        font(20,true);
        const auto title=cover?QRect(tile.x()+int(12*s),tile.bottom()-caption+int(6*s),tile.width()-int(24*s),caption-int(16*s))
                              :tile.adjusted(int(58*s),0,-int(9*s),0);
        label(title,page_==Page::All?loc("Добавить папку…"):loc("Открыть игру…"),text,cover,shortcutAction);
    };
    if(!hasContent()){
        font(24);label(QRect(margin,y,width()-2*margin,bottom-y),page_==Page::Folders?loc("Нет добавленных папок."):filePicker_?loc("Нет подходящих файлов. Измените поиск или выберите другую папку."):loc("Нет игр. Измените поиск или добавьте папку."),muted,true);
    }else if(shelf()){
        p.save();p.setClipRect(QRect(margin,y,width()-2*margin,bottom-y));
        const int w=(width()-2*margin)/count;
        for(int i=first_;i<std::min(int(rows_.size()),first_+count+int(touchOffset_>0));++i){
            const QRect card(margin+(i-first_)*w-touchOffset_,y,w-int(14*s),cardHeight());
            if(i<0){drawShortcut(card);continue;}
            const auto& e=rows_[i];
            box(card,i,{},!scrolled_&&gameFocus&&selection()==i,false,!scrolled_&&!gameFocus&&selection()==i);
            const int caption=menu_->touchInterface()?int(76*s):int(100*s);
            const int pad=int(10*s);
            const QRect art=card.adjusted(pad,pad,-pad,-caption);
            if(art.isValid())picture(art,e);
            const int inset=int(12*s),gap=int((menu_->touchInterface()?3:7)*s);
            const QRect footer(card.x()+inset,art.bottom()+1+gap,card.width()-2*inset,caption-2*gap);
            font(16);
            const int systemH=p.fontMetrics().height()+int(2*s);
            label(QRect(footer.topLeft(),QSize(footer.width(),systemH)),e.system,muted);
            font(20,true);
            gameTitle(footer.adjusted(0,systemH,0,0),entryName(e),i);
            hits_.last().rect=card.intersected(p.clipBoundingRect().toRect());
            regionFlags(e,QPointF(card.left()+16*s,card.top()+25*s),true);
            if(favorites_.contains(e.path))favoriteStar(QPointF(card.right()-25*s,card.top()+25*s),true);
        }
        p.restore();
        // Hints only: stay in the side margins, outside every card hit area.
        const qreal arrowY=y+cardHeight()/2.0;
        p.setPen(QPen(muted,2.5*s,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        if(first_>firstItem() || touchOffset_>0)p.drawPolyline(QPolygonF{QPointF(18*s,arrowY-8*s),QPointF(10*s,arrowY),QPointF(18*s,arrowY+8*s)});
        if(first_+count<rows_.size())p.drawPolyline(QPolygonF{QPointF(width()-18*s,arrowY-8*s),QPointF(width()-10*s,arrowY),QPointF(width()-18*s,arrowY+8*s)});
        if(!menu_->touchInterface()&&hasSelection()){font(17);label(QRect(margin,bottom-int(30*s),width()-2*margin,int(28*s)),QFileInfo(rows_[selection()].path).fileName(),muted);}
    }else {
        const int h=rowHeight;
        p.save();
        p.setClipRect(QRect(0,y,width(),listArea.height()),Qt::IntersectClip);
        for(int i=first_;i<std::min(int(rows_.size()),first_+count+int(touchOffset_>0));++i){
            const QRect row(margin,y+(i-first_)*h-touchOffset_,listWidth,h-5);
            if(i<0){drawShortcut(row);continue;}
            const auto& e=rows_[i];
            box(row,i,{},!scrolled_&&gameFocus&&selection()==i,false,!scrolled_&&!gameFocus&&selection()==i);
            hits_.last().rect=row.intersected(p.clipBoundingRect().toRect());
            const qreal iconSize=34*s;
            SystemIcon::draw(p,QRectF(row.x()+12*s,row.center().y()-iconSize/2,iconSize,iconSize),
                             e.system,text,e.directory,e.parent);
            font(20,!scrolled_&&selection()==i);
            const bool favorite=!filePicker_&&favorites_.contains(e.path);
            const qreal inset=(favorite?44:13)*s;
            const auto flagsWidth=regionFlags(e,QPointF(row.right()-inset,row.center().y()),false);
            label(row.adjusted(int(58*s),0,-qCeil(inset+flagsWidth),0),entryName(e),text,false,i);
            if(favorite)favoriteStar(QPointF(row.right()-24*s,row.center().y()),false);
        }
        p.restore();
        if(hasSelection()){
            const auto& e=rows_[selection()];const int x=2*margin+listWidth,w=width()-x-margin;
            const auto metadata=catalog_.media(e.path);
            const bool described=!filePicker_&&!e.directory&&!metadata.description.isEmpty();
            int top=y;
            if(filePicker_){
                font(22,true);label(QRect(x,y,w,int(120*s)),e.parent?loc("На уровень выше"):entryName(e),text,true);
                if(!e.directory){font(17);label(QRect(x,y+int(130*s),w,int(32*s)),e.system+QStringLiteral(" · %1 KiB").arg(e.size/1024.0,0,'f',1),muted);}
                top=y+int(180*s);
            }else if(!e.directory){
                font(22,true);
                const auto name=entryName(e);
                const int lines=p.fontMetrics().horizontalAdvance(name)>w?2:1;
                const int titleH=lines*p.fontMetrics().lineSpacing()+int(4*s);
                const int systemH=int(26*s),gap=int(8*s);
                const int room=panelBottom-panelTop-titleH-systemH-3*gap-int((described?76:42)*s);
                const auto* img=catalog_.image(e.path);
                const auto source=img&&!img->isNull()?img->size():QSize(4,3);
                const int height=std::min(qRound(double(w)*source.height()/source.width()),
                                          std::max(int(96*s),room));
                picture(QRect(x,panelTop,w,height),e);
                top=panelTop+height+gap;
                font(22,true);
                gameTitle(QRect(x,top,w,titleH),name,-1);
                top+=titleH+gap;
                font(17);label(QRect(x,top,w,systemH),e.system+QStringLiteral(" · %1 MiB").arg(e.size/(1024.0*1024.0),0,'f',1),muted);
                top+=systemH+gap;
            }
            font(15);
            const QRect body(x,top,w,std::max(0,panelBottom-top));
            if(described){
                const auto details=metadata.year+" "+metadata.publisher+"\n"+metadata.description;
                if(!descriptionScroll_.draw(p,body,details,muted,gameFocus,quintptr(selection())+1,GamepadTextScroll::Flow::Vertical)){
                    p.save();p.setClipRect(body,Qt::IntersectClip);p.setPen(muted);
                    p.drawText(body,Qt::AlignTop|Qt::AlignLeft|Qt::TextWordWrap,details);p.restore();
                }
            }else {
                p.setPen(muted);
                p.drawText(body,Qt::AlignTop|Qt::AlignLeft|Qt::TextWrapAnywhere,QDir::toNativeSeparators(e.path));
            }
        }
    }
    p.restore();
    if(!shelf() && !rows_.isEmpty())
        verticalHints(listArea,first_>firstItem() || touchOffset_>0,first_+count<rows_.size(),7*s);
    if(keyboard_){
#ifdef Q_OS_ANDROID
        if(touchEditor_ && touchEditor_->isVisible())return;
#endif
        const auto panel=keyboardRect();p.fillRect(panel,dark?QColor(21,29,39):QColor(229,236,242));
        p.fillRect(QRect(0,panel.top(),width(),2),OsdPalette::border());
        font(18,true);
        for(int i=0;i<keyboardKeys_.size();++i)box(keyRect(i),200000+i,keyboardKeys_[i].label,i==key_||(uppercase_&&keyboardKeys_[i].action==KeyAction::Shift)||(altGr_&&keyboardKeys_[i].action==KeyAction::AltGr));
        return;
    }
    if(actionsOpen_){
        const auto panel=actionsRect();p.fillRect(panel,bg);p.setPen(OsdPalette::border());p.drawRect(panel.adjusted(0,0,-1,-1));
        const int top=contextOpen_?48:6;
        if(contextOpen_&&hasSelection()){
            font(16,true);label(QRect(panel.x()+int(14*s),panel.y()+int(8*s),panel.width()-int(28*s),int(32*s)),entryName(rows_[selection()]),muted);
        }
        font(18,true);const auto extra=extraActions();
        const int count=popupRows(),first=popupOffset_>=0?popupOffset_/qMax(1,int(50*s)):std::clamp(actionSelection_-count/2,0,std::max(0,popupCount()-count));
        const int shift=popupOffset_>=0?popupOffset_%qMax(1,int(50*s)):0;
        p.save();
        const QRect clip=panel.adjusted(0,int(top*s),0,0);
        p.setClipRect(clip,Qt::IntersectClip);
        for(int i=first;i<std::min(popupCount(),first+count+int(shift>0));++i){const QString title=viewsOpen_?(i==0?loc("Обложки"):loc("Список")):systemsOpen_?(systemChoices_[i].isEmpty()?loc("Все системы"):systemChoices_[i]):labels[extra[i]];
            const int split=actionGroupBreak();
            const int gap=split>=first&&i>=split?10:0;
            const int rowY=panel.y()+int((top+(i-first)*50+gap)*s)-shift;
            if(i==split&&i>=first){
                p.setPen(OsdPalette::border());
                p.drawLine(QPointF(panel.left()+14*s,rowY-7*s),QPointF(panel.right()-14*s,rowY-7*s));
            }
            const QRect row(panel.x()+int(6*s),rowY,panel.width()-int(12*s),int(46*s));
            box(row,400000+i,systemsOpen_?QString():title,popupOffset_<0 && actionSelection_==i);
            hits_.last().rect=hits_.last().rect.intersected(clip);
            if(viewsOpen_&&i==int(view(page_))){
                p.setPen(QPen(accent,2*s,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
                const QPointF c(row.right()-20*s,row.center().y());
                p.drawPolyline(QPolygonF{c+QPointF(-6*s,0),c+QPointF(-2*s,4*s),c+QPointF(6*s,-5*s)});
            }
            if(systemsOpen_){
                SystemIcon::draw(p,QRectF(row.x()+10*s,row.center().y()-16*s,32*s,32*s),systemChoices_[i],text);
                label(row.adjusted(int(52*s),0,-int(9*s),0),title,text,false,400000+i);
            }
        }
        p.restore();
    }
    const QRect status(margin,height()-int((menu_->showControlHints()?75:40)*s),infoLimit,int(30*s));
    font(16);
    if(menu_->touchInterface() && shelf() && message_.isEmpty() && hasSelection())
        label(status,QFileInfo(rows_[selection()].path).fileName(),muted);
    else label(status,message_,accent);
    if(!menu_->showControlHints())return;
    QString help=(filePicker_||menu_->sectionLabel().isEmpty())?loc("%1 — открыть    %2 — назад").arg(menu_->confirmLabel(),menu_->backLabel()):loc("%1 — открыть    %2 — назад    %3 — раздел").arg(menu_->confirmLabel(),menu_->backLabel(),menu_->sectionLabel());
    if(canOpenContext(focused()))help+="    "+loc("Удержание %1 — действия").arg(menu_->confirmLabel());
    font(16,true);label(QRect(margin,height()-int(39*s),width()-2*margin,int(30*s)),help,text);
}

void GamepadLibrary::configureMedia(){auto packs=settings_.value("library/artworkPacks").toStringList();const auto shared=mediaRoot_;packs.prepend(QDir(shared).filePath("thumbnails"));packs.prepend(shared);catalog_.configureMedia(packs,false,PackSettings::disabled(settings_,mediaRoot_));}
void GamepadLibrary::editMedia(){
    const QString path=hasSelection()&&!rows_[selection()].directory?rows_[selection()].path:QString();
    auto data=catalog_.media(path);const auto originalData=data;hide();
    QDialog dialog(menu_);dialog.setWindowTitle(loc("Обложки и описания"));auto* form=new QFormLayout(&dialog);
    QLineEdit* name=nullptr;QLineEdit* description=nullptr;
    if(!path.isEmpty()){
        name=new QLineEdit(data.name,&dialog);name->setMaxLength(256);description=new QLineEdit(data.description,&dialog);description->setMaxLength(4096);
        form->addRow(loc("Название:"),name);form->addRow(loc("Описание:"),description);
        for(bool cover:{true,false}){auto* button=new QPushButton(cover?loc("Выбрать обложку…"):loc("Выбрать снимок…"),&dialog);form->addRow(button);
            connect(button,&QPushButton::clicked,&dialog,[&,cover]{auto chosen=menu_->inputDialog(cover?loc("Обложка"):loc("Снимок"),QFileInfo(path).absolutePath(),0,{"png","jpg","jpeg","webp"});if(!chosen.isEmpty())(cover?data.cover:data.snapshot)=chosen;});
        }
    }
    auto packs=settings_.value("library/artworkPacks").toStringList();
    auto* pack=new QPushButton(loc("Добавить локальный пак…"),&dialog);form->addRow(pack);
    connect(pack,&QPushButton::clicked,&dialog,[&]{
#ifdef Q_OS_ANDROID
        auto chosen=AndroidPad::importDirectory();
#else
        auto chosen=menu_->inputDialog(loc("Папка с паком обложек"),QDir::homePath(),2);
#endif
        if(!chosen.isEmpty()&&!packs.contains(chosen)&&packs.size()<32){packs<<chosen;pack->setText(loc("Паков: %1").arg(packs.size()));}});
    // Explicit removal is available without deleting artwork or source metadata.
    for(const auto& item:packs){auto* remove=new QPushButton(loc("Отключить пак: %1").arg(QFileInfo(item).fileName()),&dialog);form->addRow(remove);connect(remove,&QPushButton::clicked,&dialog,[&,item,remove]{packs.removeAll(item);remove->setEnabled(false);});}
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel,&dialog);form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(GamepadForm::exec(*menu_,dialog)==QDialog::Accepted){
        settings_.setValue("library/artworkPacks",packs);
        if(name){
            GameLibrary::Media edits;bool changed=false;
            if(name->text()!=originalData.name.left(256)){edits.name=name->text();changed=true;}
            if(description->text()!=originalData.description.left(4096)){edits.description=description->text();changed=true;}
            if(data.cover!=originalData.cover){edits.cover=data.cover;changed=true;}
            if(data.snapshot!=originalData.snapshot){edits.snapshot=data.snapshot;changed=true;}
            if(changed)catalog_.setMedia(path,edits);
        }
    }
    if(menu_->isVisible())open();
}
