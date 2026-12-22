#include "TasEditorDialog.h"
#include "UiSymbol.h"
#include "i18n/Localization.h"
#include "input/ControllerType.h"
#include "pico/accessory_port.h"
#include <QAbstractTableModel>
#include <QApplication>
#include <QCloseEvent>
#include <QListWidget>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QCheckBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QStyle>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableView>
#include <QTimer>
#include <QToolButton>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QVBoxLayout>
#include <QJsonArray>
#include <functional>
#include <algorithm>

namespace {
QString trt(const char* s){return Localization::text(QString::fromUtf8(s));}
constexpr int CurrentFrameRole=Qt::UserRole+1;
constexpr int NeedsCalculationRole=Qt::UserRole+2;
constexpr int MarkedFrameRole=Qt::UserRole+3;
const QColor CursorColor(24,160,151), PendingColor(206,139,36), PressedColor(36,139,83);
QVariant selectedId(QListWidget* list) {return list->currentItem()?list->currentItem()->data(Qt::UserRole):QVariant{};}
struct Column {QString title;unsigned player=0,field=0;quint16 mask=0;bool check=false;UiSymbol::Shape symbol=UiSymbol::None;};
}
class TasTableModel final : public QAbstractTableModel {
public:
    explicit TasTableModel(QObject* parent):QAbstractTableModel(parent) {}
    TasSnapshot state;QVector<Column> columns;unsigned playerMask=0xff;
    quint64 base=0;
    static constexpr quint64 WindowRows=8192;
    quint64 frame(int row) const {return base+quint64(std::max(0,row));}
    void showFrame(quint64 frame) {
        if(frame>=base && frame<base+WindowRows)return;
        beginResetModel();base=frame>WindowRows/2?frame-WindowRows/2:0;endResetModel();
    }
    void moveWindow(quint64 first){beginResetModel();base=std::min(first,state.frames);endResetModel();}
    std::function<void(const TasCommand&)> edit;
    int rowCount(const QModelIndex& parent={}) const override {return parent.isValid()?0:int(std::min(WindowRows,state.frames-std::min(base,state.frames)));}
    int columnCount(const QModelIndex& parent={}) const override{return parent.isValid()?0:columns.size()+1;}
    QVariant headerData(int section,Qt::Orientation orientation,int role) const override {
        if(orientation==Qt::Horizontal && section>0 && role==UiSymbol::Role)return int(columns.value(section-1).symbol);
        if(orientation==Qt::Horizontal && section>0 && role==Qt::ToolTipRole)return columns.value(section-1).title;
        if(role!=Qt::DisplayRole)return {};
        if(orientation==Qt::Vertical)return section;
        if(section==0)return trt("Кадр");
        auto title=columns.value(section-1).title;
        if(columns.value(section-1).symbol!=UiSymbol::None)return title.startsWith(QLatin1Char('P')) && title.size()>2 && title[1].isDigit()?title.left(2)+QStringLiteral("\n "):QStringLiteral(" ");
        if(title.startsWith(QLatin1Char('P')) && title.size()>2 && title[1].isDigit() && title[2]==QLatin1Char(' '))title[2]=QLatin1Char('\n');
        return title;
    }
    const MovieInput* row(int index) const {
        if(index<0 || frame(index)<state.first || frame(index)-state.first>=quint64(state.rows.size()))return nullptr;
        return &state.rows[int(frame(index)-state.first)];
    }
    qint64 value(const MovieInput& input,const Column& col) const {
        if(col.field==0)return col.mask?bool(input.buttons[col.player]&col.mask):input.buttons[col.player];
        if(col.field==1)return qint16(input.aim[col.player]);
        if(col.field==2)return qint16(input.aim[col.player]>>16);
        if(col.field==3)return (input.aim[col.player]>>32)&1;
        if(col.field==48)return ScKeyboard::held(input.pico.data(),col.player);
        if(col.field==4)return bool(input.commands&MovieTape::SoftReset);
        if(col.field>=16 && col.field<=36)return input.pico[col.field-16];
        if(col.field>=40 && col.field<=43) {
            const unsigned at=col.field>=42?12+(col.field-42)*2:4+(col.field-40)*2;
            const quint16 word=quint16(input.pico[at])|(quint16(input.pico[at+1])<<8);
            return col.field>=42?qint16(word):word;
        }
        if(col.field>=44 && col.field<=47) {
            const unsigned at=col.field==44?2:col.field==45?3:col.field==46?8+col.player/8:16;
            return bool(input.pico[at]&(1u<<(col.field==46?col.player%8:col.player)));
        }
        return 0;
    }
    QVariant data(const QModelIndex& index,int role) const override {
        if(!index.isValid())return {};
        if(role==Qt::TextAlignmentRole)return int(Qt::AlignCenter);
        if(role==CurrentFrameRole)return frame(index.row())==state.position;
        if(role==NeedsCalculationRole)return frame(index.row())>=state.calculatedThrough;
        if(index.column()==0) {
            bool marked=false;QStringList names;
            for(const auto& mark:state.markers)if(mark.frame==frame(index.row())){marked=true;if(role==Qt::ToolTipRole)names.push_back(mark.name);}
            if(role==Qt::ToolTipRole)return names.join(QStringLiteral("\n"));
            if(role==MarkedFrameRole)return marked;
            if(role==Qt::DisplayRole)return QString::number(frame(index.row()));
            return {};
        }
        const auto* input=row(index.row());if(!input)return role==Qt::DisplayRole?QVariant(QStringLiteral("…")):QVariant{};
        const auto& col=columns[index.column()-1];const auto v=value(*input,col);
        if(role==Qt::CheckStateRole && col.check)return v?Qt::Checked:Qt::Unchecked;
        if(role==UiSymbol::Role && col.check && v)return int(col.symbol!=UiSymbol::None?col.symbol:
            col.title.startsWith(QLatin1Char('P')) && col.title.size()>2 && col.title[1].isDigit()?UiSymbol::None:UiSymbol::Dot);
        if(role==Qt::DisplayRole)return col.check?(v && col.symbol==UiSymbol::None && col.title.startsWith(QLatin1Char('P')) && col.title.size()>2 && col.title[1].isDigit()?QVariant(col.title.mid(3)):QVariant{}):QVariant(v);
        if(role==Qt::EditRole)return v;
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex& index) const override {
        auto flags=Qt::ItemIsSelectable|Qt::ItemIsEnabled;
        if(index.column() && row(index.row()) && !state.busy)
            return flags|(columns[index.column()-1].check?Qt::ItemIsUserCheckable:Qt::ItemIsEditable);
        return flags;
    }
    bool setData(const QModelIndex& index,const QVariant& value,int role) override {
        if(!index.column() || !row(index.row()) || (role!=Qt::EditRole && role!=Qt::CheckStateRole))return false;
        const auto& col=columns[index.column()-1];TasCommand c;
        c.kind=col.mask?TasCommand::Buttons:TasCommand::Value;c.first=frame(index.row());c.player=col.player;c.field=col.field;c.mask=col.mask;
        bool ok=true;c.value=role==Qt::CheckStateRole?value.toInt()==Qt::Checked:value.toLongLong(&ok);
        if(!ok)return false;
        if(edit)edit(c);
        return true;
    }
    void rebuildColumns() {
        columns.clear();
        const bool pico=state.metadata.contains("picoProfile");
        for(unsigned p=0;p<MaxControllerPlayers;++p) {
            if(!(playerMask&(1u<<p)))continue;
            const auto device=state.topology.players[p].device;
            if(device==InputDisplayDevice::None || device==InputDisplayDevice::Pico)continue;
            const auto prefix=QString("P%1 ").arg(p+1);
            auto button=[&](const char* title,int bit,UiSymbol::Shape symbol=UiSymbol::None){columns.append({prefix+trt(title),p,0,quint16(1u<<bit),true,symbol});};
            const bool trainer=device==InputDisplayDevice::HeartBeat;
            const bool pad=trainer || (device>=InputDisplayDevice::MegaDrive3 && device<=InputDisplayDevice::SG1000);
            if(pad) {
                button("Вверх",4,UiSymbol::Up);button("Вниз",5,UiSymbol::Down);button("Влево",6,UiSymbol::Left);button("Вправо",7,UiSymbol::Right);
                if(trainer) {
                    button("A",1);button("B",0);button("Пульс −",10);button("Пульс +",9);
                    button("Темп −",8);button("Темп +",11);button("Start",3);
                } else if(device==InputDisplayDevice::MegaDrive3 || device==InputDisplayDevice::MegaDrive6) {
                    button("A",1);button("B",0);button("C",8);
                    if(device==InputDisplayDevice::MegaDrive6){button("X",10);button("Y",9);button("Z",11);button("Mode",2);}
                    button("Start",3);
                } else {button("1",0);button("2",8);if(device!=InputDisplayDevice::SG1000)button(device==InputDisplayDevice::GameGear?"Start":"Пауза",3);}
            } else {
                switch(device) {
                case InputDisplayDevice::LightPhaser:button("Курок",1);button("Перезарядка",2);break;
                case InputDisplayDevice::Menacer:button("Курок",1);button("B",0);button("C",8);button("Start",3);button("Перезарядка",2);break;
                case InputDisplayDevice::Justifier:button("Курок",1);button("Start",3);button("Перезарядка",2);break;
                case InputDisplayDevice::Mouse:button("Левая",1);button("Правая",0);button("Средняя",8);button("Start",3);break;
                case InputDisplayDevice::Paddle:button("1",0);break;
                case InputDisplayDevice::SportsPad:button("1",0);button("2",8);button("Пауза",3);break;
                default:break;
                }
                if(p<MaxGunPlayers) {
                    const bool relative=device==InputDisplayDevice::Mouse || device==InputDisplayDevice::SportsPad;
                    columns.append({prefix+(relative?QStringLiteral("ΔX"):QStringLiteral("X")),p,1,0,false});
                    if(device!=InputDisplayDevice::Paddle)columns.append({prefix+(relative?QStringLiteral("ΔY"):QStringLiteral("Y")),p,2,0,false});
                    if(device==InputDisplayDevice::LightPhaser || device==InputDisplayDevice::Menacer || device==InputDisplayDevice::Justifier)
                        columns.append({prefix+trt("Вне экрана"),p,3,0,true});
                }
            }
        }
        if(state.metadata.contains("scProfile") && (playerMask&1u))
            for(const auto& key : ScKeyboard::keys)
                columns.append({QString::fromLatin1(key.name),key.id,48,0,true});
        if(pico && (playerMask&1u)) {
            auto field=[&](const char* title,unsigned f,bool check=false,unsigned bit=0){columns.append({trt(title),bit,f,0,check});};
            field("Pico: активен",16,true);field("Страница",17);field("Перо X",40);field("Перо Y",41);
            const char* flags[]={"Касание","Перо рядом","Планшет","Красная кнопка","Микрофон"};
            for(unsigned i=0;i<5;++i)field(flags[i],44,true,i);
            const char* directions[]={"Вверх","Вниз","Влево","Вправо"};for(unsigned i=0;i<4;++i){field(directions[i],45,true,i);columns.back().symbol=UiSymbol::Shape(UiSymbol::Up+i);}
            const unsigned mask=spe_accessory_port_button_mask(SPEAccessoryTransport(int(state.metadata.value("picoProfile").toDouble())&255));
            for(unsigned i=0;i<21;++i)if(mask&(1u<<i))columns.append({trt("Устройство %1").arg(i+1),i,46,0,true});
            field("Мышь ΔX",42);field("Мышь ΔY",43);
            for(unsigned i=0;i<3;++i)columns.append({trt("Мышь %1").arg(i+1),i,47,0,true});
            field("Клавиша",33);field("Shift",34);field("Слово",35);field("Клавиатура",36,true);
        }
        columns.append({trt("Сброс"),0,4,0,true});
    }
    void update(const TasSnapshot& next,unsigned selectedPlayers) {
        const bool reset=state.frames!=next.frames || state.metadata!=next.metadata || !(state.topology==next.topology) || playerMask!=selectedPlayers;
        if(reset)beginResetModel();
        const auto oldFirst=state.first,oldCount=quint64(state.rows.size()),oldPosition=state.position,oldCalculated=state.calculatedThrough;
        state=next;playerMask=selectedPlayers;
        if(base>=state.frames)base=0;
        if(reset){rebuildColumns();endResetModel();return;}
        const auto first=std::max(base,std::min(oldFirst,state.first)),last=std::min(base+quint64(rowCount()),std::max(oldFirst+oldCount,state.first+quint64(state.rows.size())));
        if(last>first)emit dataChanged(index(int(first-base),0),index(int(last-1-base),columnCount()-1));
        for(const auto frame:{oldPosition,state.position})if(frame>=base && frame<base+quint64(rowCount()))emit dataChanged(index(int(frame-base),0),index(int(frame-base),columnCount()-1));
        const auto changedFirst=std::max(base,std::min(oldCalculated,state.calculatedThrough));
        const auto changedLast=std::min(base+quint64(rowCount()),std::max(oldCalculated,state.calculatedThrough));
        if(changedFirst<changedLast)emit dataChanged(index(int(changedFirst-base),0),index(int(changedLast-1-base),columnCount()-1),{NeedsCalculationRole});
    }
};
// Keep CheckStateRole for keyboard/accessibility and drag editing, but draw a
// piano roll: blank neutral cells and compact, labelled active buttons.
class TasCellDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override {
        QStyleOptionViewItem cell(option);initStyleOption(&cell,index);
        cell.features&=~QStyleOptionViewItem::HasCheckIndicator;
        const bool current=index.data(CurrentFrameRole).toBool();
        const bool pending=index.data(NeedsCalculationRole).toBool();
        const bool pressed=index.data(Qt::CheckStateRole).toInt()==Qt::Checked;
        const bool selected=cell.state.testFlag(QStyle::State_Selected);
        QColor accent=current?CursorColor:PendingColor;
        if(current || pending) {
            // Blend with the current palette so both light and dark themes work.
            const auto base=cell.palette.base().color();const double weight=current?0.27:0.14;
            cell.backgroundBrush=QColor::fromRgbF(base.redF()*(1-weight)+accent.redF()*weight,
                base.greenF()*(1-weight)+accent.greenF()*weight,base.blueF()*(1-weight)+accent.blueF()*weight);
        }
        if(pressed) {
            cell.font.setBold(true);
            if(!selected){cell.backgroundBrush=PressedColor;cell.palette.setColor(QPalette::Text,Qt::white);}
        }
        const auto* widget=cell.widget;
        (widget?widget->style():QApplication::style())->drawControl(QStyle::CE_ItemViewItem,&cell,painter,widget);
        const auto symbol=UiSymbol::Shape(index.data(UiSymbol::Role).toInt());
        QRect symbolRect(0,0,14,14);symbolRect.moveCenter(cell.rect.center());
        const auto foreground=cell.palette.color(selected?QPalette::HighlightedText:QPalette::Text);
        UiSymbol::draw(painter,symbolRect,symbol,foreground);
        if(index.column()==0) {
            if(current)UiSymbol::draw(painter,QRect(cell.rect.left()+7,cell.rect.center().y()-7,14,14),UiSymbol::Play,foreground);
            if(index.data(MarkedFrameRole).toBool())UiSymbol::draw(painter,QRect(cell.rect.right()-18,cell.rect.center().y()-6,12,12),UiSymbol::Bookmark,foreground);
        }
        if(current) {
            painter->save();painter->setPen(QPen(CursorColor,2));
            painter->drawLine(cell.rect.topLeft(),cell.rect.topRight());
            painter->drawLine(cell.rect.bottomLeft(),cell.rect.bottomRight());
            if(index.column()==0)painter->fillRect(QRect(cell.rect.left(),cell.rect.top(),4,cell.rect.height()),CursorColor);
            painter->restore();
        }
    }
};
class TasHeader final : public QHeaderView {
public:
    explicit TasHeader(QWidget* parent):QHeaderView(Qt::Horizontal,parent){}
protected:
    void paintSection(QPainter* painter,const QRect& rect,int section) const override {
        painter->save();QHeaderView::paintSection(painter,rect,section);painter->restore();
        const auto symbol=UiSymbol::Shape(model()->headerData(section,Qt::Horizontal,UiSymbol::Role).toInt());
        if(symbol==UiSymbol::None)return;
        UiSymbol::draw(painter,QRect(rect.center().x()-7,rect.bottom()-15,14,14),symbol,palette().color(QPalette::ButtonText));
    }
};
class TasGrid final : public QTableView {
public:
    explicit TasGrid(QWidget* parent):QTableView(parent) {}
    std::function<void(bool)> group;
    std::function<void(int,int,int,bool)> paint;
protected:
    void mousePressEvent(QMouseEvent* e) override {
        const auto idx=indexAt(e->pos());
        if(e->button()==Qt::LeftButton && idx.column()>0 && idx.flags().testFlag(Qt::ItemIsUserCheckable)) {
            painting_=true;column_=idx.column();last_=idx.row();checked_=idx.data(Qt::CheckStateRole).toInt()!=Qt::Checked;
            setCurrentIndex(idx);if(group)group(true);if(paint)paint(last_,last_,column_,checked_);e->accept();return;
        }
        QTableView::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if(painting_) {
            const auto idx=indexAt(e->pos());if(idx.isValid() && idx.row()!=last_) {
                if(paint)paint(std::min(last_,idx.row()),std::max(last_,idx.row()),column_,checked_);
                last_=idx.row();
            }
            e->accept();return;
        }
        QTableView::mouseMoveEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if(painting_ && e->button()==Qt::LeftButton){painting_=false;if(group)group(false);e->accept();return;}
        QTableView::mouseReleaseEvent(e);
    }
private:
    bool painting_=false,checked_=false;int column_=0,last_=0;
};
TasEditorDialog::TasEditorDialog(QWidget* parent):QDialog(parent,Qt::Dialog|Qt::CustomizeWindowHint|Qt::WindowTitleHint|Qt::WindowCloseButtonHint) {
    setObjectName("tasEditorDialog");setWindowTitle(trt("Редактор ввода (TAS)"));resize(1000,620);setWindowModality(Qt::NonModal);
    auto* layout=new QVBoxLayout(this);auto* files=new QHBoxLayout;
    auto button=[&](QHBoxLayout* row,const char* label,auto action){auto* b=new QPushButton(trt(label),this);row->addWidget(b);connect(b,&QPushButton::clicked,this,action);return b;};
    auto* project=new QToolButton(this);project->setText(trt("Проект"));project->setPopupMode(QToolButton::InstantPopup);
    auto* projectMenu=new QMenu(project);project->setMenu(projectMenu);files->addWidget(project);
    auto action=[&](const char* title,auto fn){auto* a=projectMenu->addAction(trt(title));connect(a,&QAction::triggered,this,fn);};
    action("Новый",[&]{if(confirmDiscard()){if(snapshot_.active)send(TasCommand::Close);send(TasCommand::New);}});
    action("Открыть проект…",[&]{openProject(false);});action("Сохранить проект…",[&]{saveProject();});
    projectMenu->addSeparator();action("Импорт KRM…",[&]{openProject(true);});action("Экспорт KRM…",[&]{saveProject(true);});
    undo_=button(files,"Отменить",[&]{send(TasCommand::Undo);});redo_=button(files,"Повторить",[&]{send(TasCommand::Redo);});
    files->addStretch();players_=new QToolButton(this);players_->setObjectName("tasPlayers");
    players_->setPopupMode(QToolButton::InstantPopup);playersMenu_=new QMenu(players_);players_->setMenu(playersMenu_);
    players_->setToolTip(trt("Показ и запись выбранных игроков"));files->addWidget(players_);layout->addLayout(files);
    auto* transport=new QHBoxLayout;
    // Real Qt icons avoid font fallback/emoji glyphs in the transport controls.
    auto frameButton=[&](int direction,const char* label,QStyle::StandardPixmap icon) {
        auto* b=button(transport,"",[this,direction]{TasCommand c;c.kind=TasCommand::Step;c.value=direction;emit command(c);});
        b->setIcon(style()->standardIcon(icon));b->setIconSize(QSize(16,16));b->setFixedWidth(32);
        b->setToolTip(trt(label));b->setAccessibleName(trt(label));
    };
    frameButton(-1,"Предыдущий кадр",QStyle::SP_MediaSkipBackward);
    frameButton(1,"Следующий кадр",QStyle::SP_MediaSkipForward);
    play_=button(transport,"Воспроизвести",[&]{TasCommand c;c.kind=TasCommand::Play;c.value=!snapshot_.playing;emit command(c);});
    record_=button(transport,"Запись поверх",[&]{TasCommand c;c.kind=TasCommand::Record;c.value=!snapshot_.recording;
        c.mask=quint16(playerMask_&availablePlayers_);emit command(c);});
    frame_=new QSpinBox(this);frame_->setRange(0,int(MovieTape::MaxFrames));frame_->setPrefix(trt("Кадр")+QStringLiteral(": "));transport->addWidget(frame_);
    button(transport,"Перейти",[&]{follow_->setChecked(true);TasCommand c;c.kind=TasCommand::Seek;c.first=quint64(frame_->value());emit command(c);});
    button(transport,"Отменить переход",[&]{send(TasCommand::Cancel);});
    follow_=new QCheckBox(trt("Следить"),this);follow_->setChecked(true);transport->addWidget(follow_);transport->addStretch();layout->addLayout(transport);
    auto* legend=new QHBoxLayout;
    mode_=new QLabel(this);mode_->setObjectName("tasMode");legend->addWidget(mode_);legend->addStretch();
    auto key=[&](const char* title,const QColor& color){
        auto* swatch=new QWidget(this);swatch->setFixedSize(9,9);swatch->setStyleSheet(QStringLiteral("background-color:%1;").arg(color.name()));
        legend->addWidget(swatch);legend->addWidget(new QLabel(trt(title),this));
    };
    key("Текущий кадр",CursorColor);key("Выделение",palette().highlight().color());key("Нужен расчёт",PendingColor);
    layout->addLayout(legend);
    auto* splitter=new QSplitter(Qt::Horizontal,this);splitter->setChildrenCollapsible(false);
    auto* locations=new QWidget(splitter);locations->setObjectName("tasLocations");locations->setMinimumWidth(210);
    auto* lists=new QVBoxLayout(locations);lists->setContentsMargins(0,0,0,0);
    auto* toggle=new QToolButton(this);toggle->setObjectName("tasLocationsToggle");toggle->setText(trt("Отметки и варианты"));
    toggle->setCheckable(true);toggle->setChecked(true);files->addWidget(toggle);
    connect(toggle,&QToolButton::toggled,locations,&QWidget::setVisible);
    connect(toggle,&QToolButton::toggled,this,[this]{requestRows();});
    lists->addWidget(new QLabel(trt("Отметки"),this));markers_=new QListWidget(this);markers_->setObjectName("tasMarkers");lists->addWidget(markers_,1);
    auto* markActions=new QHBoxLayout;lists->addLayout(markActions);
    auto seekMarker=[this]{if(markers_->currentItem()){TasCommand c;c.kind=TasCommand::Seek;c.first=selectedId(markers_).toULongLong();emit command(c);}};
    button(markActions,"Перейти",seekMarker);
    connect(markers_,&QListWidget::itemDoubleClicked,this,[seekMarker](QListWidgetItem*){seekMarker();});
    auto* addMark=button(markActions,"+",[&]{bool ok=false;const auto name=QInputDialog::getText(this,trt("Отметка"),trt("Название"),QLineEdit::Normal,{},&ok);
        if(ok && !name.trimmed().isEmpty()){TasCommand c;c.kind=TasCommand::AddMarker;c.first=selectedRange().first;c.path=name;emit command(c);}});
    auto* removeMark=button(markActions,"",[&]{if(markers_->currentItem()){TasCommand c;c.kind=TasCommand::RemoveMarker;c.first=selectedId(markers_).toULongLong();emit command(c);}});
    lists->addWidget(new QLabel(trt("Варианты"),this));branches_=new QListWidget(this);branches_->setObjectName("tasBranches");lists->addWidget(branches_,1);
    auto* branchActions=new QHBoxLayout;lists->addLayout(branchActions);
    auto loadBranch=[this]{if(branches_->currentItem()){TasCommand c;c.kind=TasCommand::LoadBranch;c.first=selectedId(branches_).toULongLong();emit command(c);}};
    button(branchActions,"Применить",loadBranch);
    connect(branches_,&QListWidget::itemDoubleClicked,this,[loadBranch](QListWidgetItem*){loadBranch();});
    auto* addBranch=button(branchActions,"+",[&]{bool ok=false;const auto name=QInputDialog::getText(this,trt("Вариант"),trt("Название"),QLineEdit::Normal,{},&ok);
        if(ok && !name.trimmed().isEmpty()){TasCommand c;c.kind=TasCommand::SaveBranch;c.path=name;emit command(c);}});
    auto* removeBranch=button(branchActions,"",[&]{if(branches_->currentItem()){TasCommand c;c.kind=TasCommand::RemoveBranch;c.first=selectedId(branches_).toULongLong();emit command(c);}});
    for(auto* b:{addMark,removeMark,addBranch,removeBranch}){b->setText({});b->setFixedWidth(30);b->setIcon(UiSymbol::icon(b==addMark || b==addBranch?UiSymbol::Plus:UiSymbol::Minus));}
    addMark->setToolTip(trt("Добавить отметку"));removeMark->setToolTip(trt("Удалить отметку"));
    addBranch->setToolTip(trt("Сохранить вариант"));removeBranch->setToolTip(trt("Удалить вариант"));
    model_=new TasTableModel(this);auto* grid=new TasGrid(this);grid_=grid;grid_->setObjectName("tasGrid");grid_->setModel(model_);grid_->setHorizontalHeader(new TasHeader(grid_));
    grid_->verticalHeader()->hide();grid_->verticalHeader()->setDefaultSectionSize(22);grid_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);grid_->horizontalHeader()->setDefaultSectionSize(34);
    grid_->setColumnWidth(0,84);
    grid_->setSelectionMode(QAbstractItemView::ExtendedSelection);grid_->setEditTriggers(QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed);
    grid_->setAlternatingRowColors(true);grid_->setContextMenuPolicy(Qt::CustomContextMenu);
    grid_->setItemDelegate(new TasCellDelegate(grid_));
    splitter->insertWidget(0,grid_);splitter->addWidget(locations);splitter->setStretchFactor(0,1);splitter->setStretchFactor(1,0);
    splitter->setSizes({740,230});layout->addWidget(splitter,1);
    connect(model_,&QAbstractItemModel::modelReset,this,[this]{
        grid_->setColumnWidth(0,84);
        for(int column=1;column<model_->columnCount();++column)
            {
                const auto lines=model_->headerData(column,Qt::Horizontal,Qt::DisplayRole).toString().split(QLatin1Char('\n'));
                int width=0;for(const auto& line:lines)width=std::max(width,grid_->fontMetrics().horizontalAdvance(line));
                grid_->setColumnWidth(column,std::clamp(width+12,model_->columns[column-1].check?30:64,180));
            }
    });
    model_->edit=[this](const TasCommand& c){emit command(c);};
    grid->group=[this](bool begin){send(begin?TasCommand::BeginGroup:TasCommand::EndGroup);};
    grid->paint=[this](int first,int last,int column,bool checked){
        const auto& col=model_->columns[column-1];TasCommand c;c.kind=col.mask?TasCommand::Buttons:TasCommand::Value;
        c.first=model_->frame(first);c.count=last-first+1;c.player=col.player;c.mask=col.mask;c.field=col.field;c.value=checked;
        // Reset and one-shot device events are edited one row at a time.
        if(!col.mask && (col.field==4 || col.field==17 || col.field==33 || col.field==35))c.count=1;
        emit command(c);
    };
    connect(grid_,&QTableView::doubleClicked,this,[this](const QModelIndex& index){if(index.column()==0){TasCommand c;c.kind=TasCommand::Seek;c.first=model_->frame(index.row());emit command(c);}});
    connect(grid_->verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{requestRows();});
    connect(grid_,&QWidget::customContextMenuRequested,this,[this](const QPoint& point){
        QMenu menu(this);auto* range=menu.addAction(trt("Выделить диапазон…"));connect(range,&QAction::triggered,this,&TasEditorDialog::selectRange);
        menu.addSeparator();for(const auto& item:std::initializer_list<std::pair<const char*,TasCommand::Kind>>{
            {"Копировать",TasCommand::Copy},{"Вставить",TasCommand::Paste},{"Вставить кадры…",TasCommand::Insert},
            {"Удалить кадры",TasCommand::Delete},{"Очистить ввод",TasCommand::Clear},{"Сдвинуть кнопки…",TasCommand::Shift},
            {"Повторить участок…",TasCommand::Repeat},{"Удалить всё после кадра",TasCommand::Truncate}}) {
            auto* action=menu.addAction(trt(item.first));connect(action,&QAction::triggered,this,[this,kind=item.second]{editRange(kind);});
        }
        menu.exec(grid_->viewport()->mapToGlobal(point));
    });
    auto* edits=new QHBoxLayout;
    auto* previous=button(edits,"Предыдущий участок",[&]{model_->moveWindow(model_->base>TasTableModel::WindowRows?model_->base-TasTableModel::WindowRows:0);follow_->setChecked(false);grid_->scrollToTop();requestRows();});
    auto* next=button(edits,"Следующий участок",[&]{if(model_->base+TasTableModel::WindowRows<snapshot_.frames){model_->moveWindow(model_->base+TasTableModel::WindowRows);follow_->setChecked(false);grid_->scrollToTop();requestRows();}});
    previous->setIcon(style()->standardIcon(QStyle::SP_ArrowLeft));
    next->setIcon(style()->standardIcon(QStyle::SP_ArrowRight));
    for(auto* b:{previous,next})b->setToolTip(trt("Переход между участками таблицы по %1 кадров. Длина записи не ограничена размером участка.").arg(TasTableModel::WindowRows));
    button(edits,"Копировать",[&]{editRange(TasCommand::Copy);});button(edits,"Вставить",[&]{editRange(TasCommand::Paste);});
    button(edits,"Вставить кадры…",[&]{editRange(TasCommand::Insert);});button(edits,"Удалить кадры",[&]{editRange(TasCommand::Delete);});
    button(edits,"Очистить ввод",[&]{editRange(TasCommand::Clear);});edits->addStretch();layout->addLayout(edits);
    rangeLabel_=new QLabel(this);rangeLabel_->hide();layout->addWidget(rangeLabel_);
    connect(grid_->selectionModel(),&QItemSelectionModel::selectionChanged,this,[this]{range_.reset();rangeLabel_->hide();});
    status_=new QLabel(this);error_=new QLabel(this);error_->setWordWrap(true);error_->setStyleSheet(QStringLiteral("color: #c45050"));layout->addWidget(status_);layout->addWidget(error_);
    auto shortcut=[&](QKeySequence key,auto fn){auto* s=new QShortcut(key,this);s->setContext(Qt::WidgetWithChildrenShortcut);connect(s,&QShortcut::activated,this,fn);};
    shortcut(QKeySequence::SelectAll,[&]{if(snapshot_.active && snapshot_.frames){range_=std::make_pair(quint64(0),snapshot_.frames);rangeLabel_->setText(trt("Выделены кадры %1–%2").arg(0).arg(snapshot_.frames-1));rangeLabel_->show();}});
    shortcut(QKeySequence::Save,[&]{saveProject();});
    shortcut(QKeySequence::Open,[&]{openProject(false);});
    shortcut(QKeySequence::Undo,[&]{send(TasCommand::Undo);});shortcut(QKeySequence::Redo,[&]{send(TasCommand::Redo);});
    shortcut(QKeySequence::Copy,[&]{editRange(TasCommand::Copy);});shortcut(QKeySequence::Paste,[&]{editRange(TasCommand::Paste);});
    shortcut(QKeySequence(Qt::Key_Delete),[&]{editRange(TasCommand::Clear);});
}
void TasEditorDialog::updatePlayerSelection() {
    QStringList names;
    for(auto* action:playersMenu_->actions())if(action->isCheckable()) {
        const bool checked=bool(playerMask_&(1u<<action->data().toUInt()));
        action->setChecked(checked);if(checked)names.push_back(action->text());
    }
    players_->setText((playerMask_&availablePlayers_)==availablePlayers_?trt("Все игроки"):
        names.isEmpty()?trt("Игроки"):names.join(QStringLiteral(", ")));
    model_->update(snapshot_,playerMask_);requestRows();
    record_->setEnabled(snapshot_.active && (snapshot_.recording || (!snapshot_.busy && !snapshot_.seeking && (playerMask_&availablePlayers_))));
}
void TasEditorDialog::send(TasCommand::Kind kind){TasCommand c;c.kind=kind;emit command(c);}
std::pair<quint64,quint64> TasEditorDialog::selectedRange() const {
    if(range_)return *range_;
    const auto selection=grid_->selectionModel()->selection();
    if(selection.isEmpty())return {model_->frame(grid_->currentIndex().row()),1};
    int first=int(MovieTape::MaxFrames),last=0;for(const auto& range:selection){first=std::min(first,range.top());last=std::max(last,range.bottom());}
    return {model_->frame(first),quint64(last-first+1)};
}
void TasEditorDialog::selectRange() {
    if(!snapshot_.active || !snapshot_.frames)return;
    QDialog dialog(this);dialog.setWindowTitle(trt("Выделить диапазон"));auto* layout=new QFormLayout(&dialog);
    QSpinBox first,last;first.setRange(0,int(snapshot_.frames-1));last.setRange(0,int(snapshot_.frames-1));
    const auto current=selectedRange();first.setValue(int(current.first));last.setValue(int(current.first+current.second-1));
    layout->addRow(trt("Первый кадр"),&first);layout->addRow(trt("Последний кадр"),&last);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout->addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted)return;
    const quint64 begin=quint64(std::min(first.value(),last.value())),end=quint64(std::max(first.value(),last.value()));
    model_->showFrame(begin);grid_->scrollTo(model_->index(int(begin-model_->base),0));requestRows();follow_->setChecked(false);
    range_=std::make_pair(begin,end-begin+1);rangeLabel_->setText(trt("Выделены кадры %1–%2").arg(begin).arg(end));rangeLabel_->show();
}
void TasEditorDialog::editRange(TasCommand::Kind kind) {
    if(!snapshot_.active)return;
    const auto range=selectedRange();TasCommand c;c.kind=kind;c.first=range.first;c.count=range.second;
    if(kind==TasCommand::Insert){bool ok=false;c.count=quint64(QInputDialog::getInt(this,trt("Вставить кадры"),trt("Количество"),int(range.second),1,1000000000,1,&ok));if(!ok)return;}
    if(kind==TasCommand::Shift){bool ok=false;c.value=QInputDialog::getInt(this,trt("Сдвинуть кнопки"),trt("Кадры: минус — раньше, плюс — позже"),1,-1000000000,1000000000,1,&ok);if(!ok)return;
        std::array<quint16,MaxControllerPlayers> masks{};
        for(const auto& selected:grid_->selectionModel()->selection())for(int column=std::max(1,selected.left());column<=selected.right();++column) {
            const auto& col=model_->columns[column-1];if(col.mask)masks[col.player]|=col.mask;
        }
        if(std::none_of(masks.begin(),masks.end(),[](quint16 mask){return mask!=0;})) {error_->setText(trt("Выберите столбцы кнопок для сдвига."));return;}
        send(TasCommand::BeginGroup);
        for(unsigned p=0;p<MaxControllerPlayers;++p)if(masks[p]){c.player=p;c.mask=masks[p];emit command(c);}
        send(TasCommand::EndGroup);return;
    }
    if(kind==TasCommand::Repeat){bool ok=false;c.value=QInputDialog::getInt(this,trt("Повторить участок"),trt("Количество копий"),1,1,10000,1,&ok);if(!ok)return;}
    if(kind==TasCommand::Truncate)c.first=std::min(snapshot_.frames,c.first+1);
    emit command(c);
}
void TasEditorDialog::openProject(bool import) {
    if(snapshot_.busy || !confirmDiscard())return;
    const auto path=QFileDialog::getOpenFileName(this,trt(import?"Импорт записи ввода":"Открыть проект TAS"),directory_,
        import?QStringLiteral("Kega input (*.krm)"):QStringLiteral("Kega TAS (*.krtas)"));
    if(path.isEmpty())return;
    if(snapshot_.active)send(TasCommand::Close);
    TasCommand c;c.kind=import?TasCommand::Import:TasCommand::LoadProject;c.path=path;emit command(c);
}
void TasEditorDialog::saveProject(bool exportMovie) {
    if(!snapshot_.active || snapshot_.busy)return;
    QString proposed=snapshot_.path;
    if(proposed.isEmpty())proposed=directory_+QStringLiteral("/")+(snapshot_.gameName.isEmpty()?QStringLiteral("edited"):snapshot_.gameName)+QStringLiteral(".krtas");
    if(exportMovie)proposed=proposed.left(proposed.size()-6)+QStringLiteral(".krm");
    auto path=QFileDialog::getSaveFileName(this,trt(exportMovie?"Экспорт записи ввода":"Сохранить проект TAS"),proposed,
        exportMovie?QStringLiteral("Kega input (*.krm)"):QStringLiteral("Kega TAS (*.krtas)"));
    if(path.isEmpty())return;
    const auto suffix=exportMovie?QStringLiteral(".krm"):QStringLiteral(".krtas");
    if(!path.endsWith(suffix,Qt::CaseInsensitive))path+=suffix;
    TasCommand c;c.kind=exportMovie?TasCommand::Export:TasCommand::SaveProject;c.path=path;emit command(c);
}
bool TasEditorDialog::confirmDiscard() {
    if(!snapshot_.dirty)return true;
    return QMessageBox::question(this,trt("Редактор ввода (TAS)"),trt("Закрыть проект без сохранения изменений?"),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)==QMessageBox::Yes;
}
void TasEditorDialog::reject(){close();}
void TasEditorDialog::closeEvent(QCloseEvent* e){if(!confirmDiscard()){e->ignore();return;}send(TasCommand::Close);QDialog::closeEvent(e);}
void TasEditorDialog::showEvent(QShowEvent* e){QDialog::showEvent(e);requestRows();}
void TasEditorDialog::resizeEvent(QResizeEvent* e){QDialog::resizeEvent(e);requestRows();}
void TasEditorDialog::requestRows() {
    if(rowsQueued_)return;
    rowsQueued_=true;QTimer::singleShot(0,this,[this]{rowsQueued_=false;
        const int top=std::max(0,grid_->rowAt(0)),bottom=grid_->rowAt(grid_->viewport()->height()-1);
        const quint64 first=model_->frame(top),last=std::min(snapshot_.frames,model_->frame(bottom>=top?bottom:top+64)+1);
        if(snapshot_.active && first>=snapshot_.first && last<=snapshot_.first+quint64(snapshot_.rows.size()))return;
        TasCommand c;c.kind=TasCommand::Rows;c.first=model_->base+quint64(std::max(0,top-32));c.count=quint64(std::clamp((bottom>=top?bottom-top:64)+96,128,512));c.request=++request_;emit command(c);
    });
}
void TasEditorDialog::setSnapshot(const TasSnapshot& next) {
    const auto previousPosition=snapshot_.position;
    bool marksChanged=next.markers.size()!=snapshot_.markers.size();
    if(!marksChanged)for(size_t i=0;i<next.markers.size();++i)marksChanged|=next.markers[i].frame!=snapshot_.markers[i].frame || next.markers[i].name!=snapshot_.markers[i].name;
    bool branchesChanged=next.branches.size()!=snapshot_.branches.size();
    if(!branchesChanged)for(size_t i=0;i<next.branches.size();++i)branchesChanged|=next.branches[i].id!=snapshot_.branches[i].id || next.branches[i].name!=snapshot_.branches[i].name || next.branches[i].frame!=snapshot_.branches[i].frame;
    snapshot_=next;
    setWindowTitle(trt("Редактор ввода (TAS)")+(next.path.isEmpty()?QString():QStringLiteral(" — ")+QFileInfo(next.path).fileName())+(next.dirty?QStringLiteral(" *"):QString()));
    auto updateList=[](QListWidget* list,const auto& values,auto id,auto text){
        const auto previous=selectedId(list);const int scroll=list->verticalScrollBar()->value();
        const QSignalBlocker blocker(list);list->clear();
        for(const auto& value:values) {
            auto* item=new QListWidgetItem(text(value),list);item->setData(Qt::UserRole,QVariant::fromValue(id(value)));
            item->setToolTip(item->text());if(item->data(Qt::UserRole)==previous)list->setCurrentItem(item);
        }
        if(!list->currentItem() && list->count())list->setCurrentRow(0);
        list->verticalScrollBar()->setValue(scroll);
    };
    if(marksChanged)updateList(markers_,next.markers,[](const auto& m){return m.frame;},[](const auto& m){return QString::number(m.frame)+QStringLiteral(" · ")+m.name;});
    if(branchesChanged)updateList(branches_,next.branches,[](const auto& b){return b.id;},[](const auto& b){return QString::number(b.frame)+QStringLiteral(" · ")+b.name;});
    unsigned available=0;
    for(unsigned p=0;p<MaxControllerPlayers;++p)if(next.topology.players[p].device!=InputDisplayDevice::None)available|=1u<<p;
    if(available!=availablePlayers_) {
        const bool all=(playerMask_&availablePlayers_)==availablePlayers_;
        availablePlayers_=available;if(all)playerMask_=available;
        playersMenu_->clear();auto* allPlayers=playersMenu_->addAction(trt("Все игроки"));
        connect(allPlayers,&QAction::triggered,this,[this]{playerMask_=availablePlayers_;updatePlayerSelection();});
        playersMenu_->addSeparator();
        for(unsigned p=0;p<MaxControllerPlayers;++p)if(available&(1u<<p)) {
            auto* action=playersMenu_->addAction(QStringLiteral("P%1").arg(p+1));action->setCheckable(true);action->setData(p);
            action->setObjectName(QStringLiteral("tasPlayer%1").arg(p+1));
            connect(action,&QAction::triggered,this,[this,p](bool checked){
                if(checked)playerMask_|=1u<<p;else playerMask_&=~(1u<<p);updatePlayerSelection();
            });
        }
        updatePlayerSelection();
    }
    model_->update(next,playerMask_);grid_->setEnabled(next.active && !next.busy);
    markers_->parentWidget()->setEnabled(next.active && !next.busy);
    undo_->setEnabled(next.canUndo && !next.busy);redo_->setEnabled(next.canRedo && !next.busy);
    play_->setText(trt(next.playing?"Пауза":"Воспроизвести"));record_->setText(trt(next.recording?"Закончить запись":"Запись поверх"));
    play_->setEnabled(next.active && !next.seeking);record_->setEnabled(next.active && (next.recording || (!next.busy && !next.seeking && (playerMask_&availablePlayers_))));
    const auto modeText=!next.active?trt("Нет проекта"):next.recording?
        trt(next.playing?"Запись поверх — идёт":"Запись поверх — пауза"):next.seeking?trt("Пересчёт"):
        trt(next.playing?"Воспроизведение":"Просмотр — пауза");
    mode_->setText(modeText);
    auto modePalette=palette();if(next.recording)modePalette.setColor(QPalette::WindowText,palette().base().color().lightness()<128?QColor(255,131,131):QColor(178,34,34));
    mode_->setPalette(modePalette);auto modeFont=font();modeFont.setBold(true);mode_->setFont(modeFont);
    error_->setText(next.error);status_->setText(next.active?trt("Кадр %1 / %2 · кэш %3 МиБ · ввод %4 МиБ%5")
        .arg(next.position).arg(next.frames).arg(double(next.cacheBytes)/1048576,0,'f',1).arg(double(next.inputBytes)/1048576,0,'f',1)
        .arg(next.seeking?trt(" · переход к %1").arg(next.target):QString()):trt("Создайте проект или импортируйте запись KRM."));
    if(next.busy)status_->setText(trt("Операция с файлом…"));
    if(follow_->isChecked() && next.position<next.frames) {
        model_->showFrame(next.position);
        if(next.playing || next.seeking || next.position!=previousPosition)
            grid_->scrollTo(model_->index(int(next.position-model_->base),0),QAbstractItemView::EnsureVisible);
    }
    if(next.active && next.viewRequest>=request_ && model_->row(std::max(0,grid_->rowAt(0)))==nullptr && next.frames)requestRows();
}
