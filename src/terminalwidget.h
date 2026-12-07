#pragma once

#include <QWidget>

class QQuickWidget;
class QVBoxLayout;

// Terminal osadzony w panelu (QMLTermWidget - silnik z cool-retro-term).
// Dla sciezek docker:// uruchamia powloke wewnatrz kontenera.
class TerminalWidget : public QWidget
{
    Q_OBJECT
public:
    explicit TerminalWidget(QWidget *parent = nullptr);

    // Uruchamia powloke w katalogu panelu albo - jesli juz dziala w tym
    // samym miejscu (lokalnie / ten sam kontener) - robi w niej "cd".
    void openAt(const QString &path);
    void focusTerminal();
    bool hasTerminalFocus() const;
    bool isRunning() const { return m_session != nullptr; }

signals:
    void finished();     // powloka sie zakonczyla (np. "exit")
    void focusEntered();

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

private slots:
    void onSessionFinished();

private:
    void start(const QString &path);
    void stop();
    void sendText(const QString &text);
    bool busy() const; // w terminalu dziala program (vim, mc...) - nie wpisujemy "cd"

    QVBoxLayout *m_layout;
    QQuickWidget *m_quick = nullptr;
    QObject *m_session = nullptr;
    QString m_context; // "local" albo "docker:<kontener>"
};
