#include "panelview.h"

#include <QHeaderView>
#include <QKeyEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QPainter>
#include <utility>
#include <QStyledItemDelegate>

namespace {

// Zaznaczone pliki: pogrubiony, czerwony tekst (jak w Total Commanderze),
// zeby bylo je wyraznie widac obok kursora.
class PanelDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

protected:
    void initStyleOption(QStyleOptionViewItem *opt, const QModelIndex &index) const override
    {
        QStyledItemDelegate::initStyleOption(opt, index);
        if (!(opt->state & QStyle::State_Selected))
            return;
        const bool dark = opt->palette.color(QPalette::Base).lightness() < 128;
        const QColor mark = dark ? QColor(255, 110, 110) : QColor(200, 0, 0);
        opt->palette.setColor(QPalette::Text, mark);
        opt->palette.setColor(QPalette::HighlightedText, mark);
        opt->palette.setColor(QPalette::WindowText, mark);
        opt->font.setBold(true);
        opt->state &= ~QStyle::State_Selected; // bez tla zaznaczenia - tlo ma tylko kursor
    }
};

}

PanelView::PanelView(QWidget *parent)
    : QTreeView(parent)
{
    setItemDelegate(new PanelDelegate(this));
    setRootIsDecorated(false);
    setItemsExpandable(false);
    setUniformRowHeights(true);
    setSortingEnabled(true);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setAllColumnsShowFocus(true);

    // Drag & drop miedzy panelami (i z/do innych programow)
    setDragEnabled(true);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::DragDrop);
    setDefaultDropAction(Qt::CopyAction);
}

void PanelView::dragMoveEvent(QDragMoveEvent *event)
{
    m_lastDropPos = viewport()->mapToGlobal(event->pos());
    QTreeView::dragMoveEvent(event);
}

void PanelView::dropEvent(QDropEvent *event)
{
    m_lastDropPos = viewport()->mapToGlobal(event->pos());
    QTreeView::dropEvent(event);
}

void PanelView::setCursorRow(const QModelIndex &index)
{
    if (!index.isValid())
        return;
    selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
    scrollTo(index);
}

QItemSelectionModel::SelectionFlags PanelView::selectionCommand(const QModelIndex &index,
                                                                const QEvent *event) const
{
    // Klawiatura nie zmienia zaznaczenia - robimy to sami w keyPressEvent.
    if (event && event->type() == QEvent::KeyPress)
        return QItemSelectionModel::NoUpdate;
    return QTreeView::selectionCommand(index, event);
}

void PanelView::keyPressEvent(QKeyEvent *e)
{
    const QModelIndex cur = currentIndex();
    const bool shiftNav = (e->modifiers() & Qt::ShiftModifier)
        && (e->key() == Qt::Key_Up || e->key() == Qt::Key_Down || e->key() == Qt::Key_PageUp
            || e->key() == Qt::Key_PageDown || e->key() == Qt::Key_Home || e->key() == Qt::Key_End);
    if (!shiftNav && e->key() != Qt::Key_Shift)
        resetAnchor();
    const auto rows = QItemSelectionModel::Rows;

    if ((e->key() == Qt::Key_Insert || e->key() == Qt::Key_Space) && cur.isValid()) {
        if (model()->flags(cur) & Qt::ItemIsSelectable)
            selectionModel()->select(cur, QItemSelectionModel::Toggle | rows);
        if (e->key() == Qt::Key_Insert)
            setCursorRow(indexBelow(cur));
        viewport()->update();
        return;
    }

    if ((e->modifiers() & Qt::ShiftModifier) && cur.isValid()
        && (e->key() == Qt::Key_Up || e->key() == Qt::Key_Down
            || e->key() == Qt::Key_PageUp || e->key() == Qt::Key_PageDown
            || e->key() == Qt::Key_Home || e->key() == Qt::Key_End)) {
        // Zakres od punktu startu (kotwicy) do kursora. Ruch w druga strone
        // zmniejsza zakres i przywraca poprzedni stan wierszy - czyli odznacza.
        // Gdy wiersz startowy byl zaznaczony, Shift+strzalki odznaczaja.
        if (m_anchorRow < 0) {
            m_anchorRow = cur.row();
            m_anchorBase = selectionModel()->selection();
            m_anchorDeselect = selectionModel()->isSelected(cur);
        }
        QTreeView::keyPressEvent(e);
        const QModelIndex now = currentIndex();
        if (now.isValid()) {
            const QModelIndex parent = cur.parent();
            // Jak w TC: zaznaczane sa wiersze, przez ktore kursor przeszedl; wiersz pod kursorem
            // nie (chyba ze kursor dobil do poczatku/konca listy - wtedy tez).
            int a = m_anchorRow, b = now.row();
            const bool edge = now.row() == 0 || now.row() == model()->rowCount(parent) - 1;
            if (!edge || now.row() == m_anchorRow) {
                if (b > a) --b;
                else if (b < a) ++b;
                else b = a - 1; // powrot do startu: pusty zakres
            }
            if (b < a && now.row() != m_anchorRow) std::swap(a, b);
            QItemSelection range;
            for (int r = a; r <= b && r < model()->rowCount(parent); ++r) {
                const QModelIndex i = model()->index(r, 0, parent);
                if (model()->flags(i) & Qt::ItemIsSelectable) // ".." nigdy
                    range.select(i, model()->index(r, model()->columnCount(parent) - 1, parent));
            }
            selectionModel()->select(m_anchorBase, QItemSelectionModel::ClearAndSelect | rows);
            if (m_anchorBase.isEmpty())
                selectionModel()->clearSelection();
            selectionModel()->select(range, (m_anchorDeselect ? QItemSelectionModel::Deselect : QItemSelectionModel::Select) | rows);
            viewport()->update();
        }
        return;
    }

    if (e->key() == Qt::Key_Escape) {
        clearSelection();
        return;
    }

    QTreeView::keyPressEvent(e);
}

void PanelView::drawRow(QPainter *painter, const QStyleOptionViewItem &option,
                        const QModelIndex &index) const
{
    const QModelIndex cur = currentIndex();
    if (cur.isValid() && index.row() == cur.row() && index.parent() == cur.parent()) {
        // Kursor = ramka + delikatne tlo (zaznaczenie wyglada inaczej - czerwony tekst)
        QColor fill = palette().color(QPalette::Highlight);
        fill.setAlpha(hasFocus() ? 50 : 28);
        painter->fillRect(option.rect, fill);
        QTreeView::drawRow(painter, option, index);
        painter->save();
        QColor frame = palette().color(QPalette::Highlight);
        if (!hasFocus())
            frame.setAlpha(170); // nieaktywny panel: cienka ramka
        QPen pen(frame, hasFocus() ? 2 : 1);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(QRectF(option.rect).adjusted(1, 1, -1, -1));
        painter->restore();
        return;
    }
    QTreeView::drawRow(painter, option, index);
}

void PanelView::currentChanged(const QModelIndex &current, const QModelIndex &previous)
{
    QTreeView::currentChanged(current, previous);
    viewport()->update();
}

void PanelView::focusInEvent(QFocusEvent *event)
{
    QTreeView::focusInEvent(event);
    viewport()->update();
}

void PanelView::focusOutEvent(QFocusEvent *event)
{
    QTreeView::focusOutEvent(event);
    viewport()->update();
}

void PanelView::resetAnchor()
{
    m_anchorRow = -1;
    m_anchorBase.clear();
}

void PanelView::mousePressEvent(QMouseEvent *e)
{
    resetAnchor();
    QTreeView::mousePressEvent(e);
}

void PanelView::reset()
{
    resetAnchor(); // nowy katalog / przeladowanie
    QTreeView::reset();
}
