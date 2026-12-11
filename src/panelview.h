#pragma once

#include <QItemSelection>
#include <QTreeView>

// Lista plikow w stylu "commandera": kursor (pasek) jest niezalezny od
// zaznaczenia. Strzalki i zwykle klikniecie tylko przesuwaja kursor; Insert/Spacja
// i Ctrl+klik zaznaczaja, Shift+strzalki i Shift+klik zaznaczaja zakres.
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
    void keyReleaseEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void startDrag(Qt::DropActions supportedActions) override;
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
    // Shift+strzalki: zakres od pliku startowego do kursora, liczony od nowa przy kazdym ruchu
    bool m_shiftActive = false;
    int m_anchorRow = -1;          // plik, na ktorym zaczal sie ruch z Shiftem
    QItemSelection m_anchorBase;   // zaznaczenie sprzed ruchu z Shiftem
    bool m_shiftDeselect = false;  // plik startowy byl zaznaczony - odznaczanie
    bool m_cursorIncluded = false; // plik pod kursorem tez w zakresie (Home/End, koniec listy)

    QPoint m_lastDropPos;

    // Przeciaganie niezaznaczonego pliku (zwykle klikniecie go nie zaznacza)
    QPersistentModelIndex m_pressIndex;
    QPoint m_pressPos;
    QPersistentModelIndex m_dragIndex;
};
