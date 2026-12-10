#pragma once
#include <QTableWidget>
#include <QHeaderView>
#include <QStyledItemDelegate>
#include <QPainter>

// Shared presentation for game, command and interface binding tables.
constexpr int waitingForBindingRole = Qt::UserRole + 1;

class BindingCellDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        if (!index.data(waitingForBindingRole).toBool()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        // Native selection styles vary. Paint the waiting cell consistently,
        // including when focus has moved from the table to the input handler.
        painter->save();
        painter->fillRect(option.rect, QColor(169, 45, 49));
        QFont font = option.font;
        font.setBold(true);
        painter->setFont(font);
        painter->setPen(Qt::white);
        const QRect bounds = option.rect.adjusted(4, 0, -4, 0);
        const QString text = painter->fontMetrics().elidedText(index.data().toString(),
                                                               option.textElideMode, bounds.width());
        painter->drawText(bounds, Qt::AlignLeading | Qt::AlignVCenter | Qt::TextSingleLine, text);
        painter->restore();
    }
};

inline void configureBindingTable(QTableWidget* table,int keyboardWidth) {
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(30);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setItemDelegate(new BindingCellDelegate(table));
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Fixed);
    table->horizontalHeader()->resizeSection(1,keyboardWidth);
    table->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);
    if(table->columnCount()>3){
        table->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Fixed);
        table->horizontalHeader()->resizeSection(3,112);
    }
    table->setAlternatingRowColors(true);
}
