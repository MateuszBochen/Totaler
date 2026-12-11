#include "panelview.h"

#include <QApplication>
#include <QDrag>
#include <QHeaderView>
#include <QMimeData>
#include <QMouseEvent>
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
    if (event && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease
                  || event->type() == QEvent::MouseButtonDblClick)) {
        const auto *me = static_cast<const QMouseEvent *>(event);
        // Ctrl+klik (przelacz) i Shift+klik (zakres) - jak zwykle
        if (me->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier))
            return QTreeView::selectionCommand(index, event);
        // Prawy klik na niezaznaczonym: menu dla tego pliku, wiec zaznaczenie znika.
        // Na zaznaczonym: menu dla calego zaznaczenia.
        if (me->button() == Qt::RightButton && event->type() == QEvent::MouseButtonPress)
            return index.isValid() && !selectionModel()->isSelected(index) ? QItemSelectionModel::Clear
                                                                           : QItemSelectionModel::NoUpdate;
        // Zwykle klikniecie tylko przesuwa kursor (na czerwono: Spacja, Insert, Ctrl/Shift+klik)
        return QItemSelectionModel::NoUpdate;
    }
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

    if (shiftNav && cur.isValid()) {
        // Zakres od pliku startowego do kursora, bez pliku pod kursorem: zmieniaja sie pliki,
        // z ktorych kursor schodzi, a ruch w druga strone (z trzymanym Shiftem) je przywraca.
        // Plik startowy niezaznaczony - zaznaczanie, zaznaczony - odznaczanie.
        // Plik pod kursorem dochodzi przy Shift+Home/End i przy Shift+strzalce na koncu listy;
        // strzalka w druga strone najpierw zdejmuje tylko jego (jeden plik na nacisniecie).
        const QModelIndex parent = cur.parent();
        const int from = cur.row();
        const int last = model()->rowCount(parent) - 1;
        if (!m_shiftActive) {
            m_shiftActive = true;
            m_anchorRow = from;
            m_anchorBase = selectionModel()->selection();
            m_shiftDeselect = selectionModel()->isSelected(cur);
            m_cursorIncluded = false;
        }
        const bool up = e->key() == Qt::Key_Up, down = e->key() == Qt::Key_Down;
        const bool wouldMove = (up && from > 0) || (down && from < last);
        if (m_cursorIncluded && (up || down) && wouldMove) {
            m_cursorIncluded = false; // tylko zdejmij plik pod kursorem, kursor zostaje
        } else {
            QTreeView::keyPressEvent(e); // ruch kursora (selectionCommand: NoUpdate)
            const int to = currentIndex().isValid() ? currentIndex().row() : from;
            m_cursorIncluded = to == from || e->key() == Qt::Key_Home || e->key() == Qt::Key_End;
        }
        const int now = currentIndex().isValid() ? currentIndex().row() : from;
        int a = m_anchorRow, b = now;
        if (b > a) --b;        // w dol: od startu do wiersza nad kursorem
        else if (b < a) ++b;   // w gore: od wiersza pod kursorem do startu
        else b = a - 1;        // kursor na starcie: pusto
        if (b < a && now != m_anchorRow)
            std::swap(a, b);
        if (m_cursorIncluded) {
            a = qMin(a, now);
            b = qMax(b, now);
            if (now == m_anchorRow)
                a = b = now;
        }
        QItemSelection range;
        for (int r = a; r <= b && r <= last; ++r) {
            const QModelIndex i = model()->index(r, 0, parent);
            if (model()->flags(i) & Qt::ItemIsSelectable) // ".." nigdy
                range.select(i, model()->index(r, model()->columnCount(parent) - 1, parent));
        }
        selectionModel()->select(m_anchorBase, QItemSelectionModel::ClearAndSelect | rows);
        if (m_anchorBase.isEmpty())
            selectionModel()->clearSelection();
        selectionModel()->select(range, (m_shiftDeselect ? QItemSelectionModel::Deselect : QItemSelectionModel::Select) | rows);
        viewport()->update();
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
    m_shiftActive = false;
    m_anchorRow = -1;
    m_anchorBase.clear();
}

void PanelView::keyReleaseEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Shift)
        resetAnchor(); // nastepny ruch z Shiftem ustali tryb od nowa
    QTreeView::keyReleaseEvent(e);
}

void PanelView::mousePressEvent(QMouseEvent *e)
{
    resetAnchor();
    m_pressPos = e->pos();
    const QModelIndex idx = indexAt(e->pos());
    // Zwykle klikniecie na niezaznaczonym pliku: ewentualne przeciaganie obslugujemy sami
    // (Qt przeciaga tylko zaznaczone elementy).
    m_pressIndex = e->button() == Qt::LeftButton && !(e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier))
                       && idx.isValid() && !selectionModel()->isSelected(idx)
                       && (model()->flags(idx) & Qt::ItemIsDragEnabled)
                   ? QPersistentModelIndex(idx)
                   : QPersistentModelIndex();
    QTreeView::mousePressEvent(e);
}

void PanelView::mouseMoveEvent(QMouseEvent *e)
{
    if (m_pressIndex.isValid() && (e->buttons() & Qt::LeftButton)) {
        // Bez przekazania dalej - inaczej ruch myszy zaznaczylby wiersz
        if ((e->pos() - m_pressPos).manhattanLength() >= QApplication::startDragDistance()) {
            m_dragIndex = m_pressIndex;
            m_pressIndex = QPersistentModelIndex();
            startDrag(model()->supportedDragActions());
        }
        return;
    }
    m_pressIndex = QPersistentModelIndex();
    QTreeView::mouseMoveEvent(e);
}

void PanelView::startDrag(Qt::DropActions supportedActions)
{
    // Przeciagany jest niezaznaczony plik spod myszy albo cale zaznaczenie
    QModelIndexList indexes;
    if (m_dragIndex.isValid())
        indexes << model()->index(m_dragIndex.row(), 0, m_dragIndex.parent());
    else
        indexes = selectionModel()->selectedRows(0);
    m_dragIndex = QPersistentModelIndex();
    if (indexes.isEmpty())
        return;
    QMimeData *data = model()->mimeData(indexes);
    if (!data)
        return;
    auto *drag = new QDrag(this);
    drag->setMimeData(data);
    const QIcon icon = indexes.first().data(Qt::DecorationRole).value<QIcon>();
    if (!icon.isNull())
        drag->setPixmap(icon.pixmap(32, 32));
    // Wlasciwa operacja (kopiuj/przenies) dzieje sie po stronie upuszczenia - tu nic nie usuwamy
    drag->exec(supportedActions, defaultDropAction());
}

void PanelView::reset()
{
    resetAnchor(); // nowy katalog / przeladowanie
    QTreeView::reset();
}
