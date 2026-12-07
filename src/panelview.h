#pragma once

#include <QItemSelection>
#include <QTreeView>

// Lista plikow w stylu "commandera": kursor (pasek) jest niezalezny od
// zaznaczenia. Strzalki tylko przesuwaja kursor, Insert/Spacja zaznacza,
// Shift+strzalki zaznacza idac w gore/dol.
class PanelView : public QTreeView
{
    Q_OBJECT
public:
    explicit PanelView(QWidget *parent = nullptr);

    void setCursorRow(const QModelIndex &index);
    QPoint lastDropPos() const { return m_lastDropPos; }

protected:
    QItemSelectionModel::SelectionFlags selectionCommand(const QModelIndex &index,
                                                         const QEvent *event) const override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void reset() override;
    void drawRow(QPainter *painter, const QStyleOptionViewItem &option,
                 const QModelIndex &index) const override;
    void currentChanged(const QModelIndex &current, const QModelIndex &previous) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void resetAnchor();
    int m_anchorRow = -1;            // Shift+strzalki: wiersz startowy zakresu
    QItemSelection m_anchorBase;     // zaznaczenie sprzed rozpoczecia zakresu
    bool m_anchorDeselect = false;

    QPoint m_lastDropPos;
};
