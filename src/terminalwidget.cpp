#include "terminalwidget.h"
#include "remote.h"
#include "docker.h"

#include <QDir>
#include <QFocusEvent>
#include <QFontDatabase>
#include <QFontInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWidget>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace {

// Tab ma trafiac do terminala (dopelnianie w bashu), a nie przenosic fokus.
class TermQuickWidget : public QQuickWidget
{
public:
    using QQuickWidget::QQuickWidget;

protected:
    bool focusNextPrevChild(bool) override { return false; }
};

QString shellQuote(const QString &s)
{
    QString q = s;
    q.replace(QLatin1Char('\''), QLatin1String("'\\''"));
    return QLatin1Char('\'') + q + QLatin1Char('\'');
}

QString contextOf(const QString &path)
{
    QString container;
    if (Vfs::parseDocker(path, &container, nullptr))
        return QStringLiteral("docker:") + container;
    const QString key = Remote::keyOf(path);
    if (!key.isEmpty())
        return QStringLiteral("ssh:") + key;
    return QStringLiteral("local");
}

// Katalog do "cd" w powloce: w kontenerze, na maszynie zdalnej albo lokalnie
QString shellDir(const QString &path)
{
    QString inner;
    if (Vfs::parseDocker(path, nullptr, &inner))
        return inner;
    return Remote::remotePath(path);
}

}

TerminalWidget::TerminalWidget(QWidget *parent)
    : QWidget(parent)
{
    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    setMinimumHeight(60);
}

void TerminalWidget::openAt(const QString &path)
{
    if (!isRunning() || contextOf(path) != m_context) {
        start(path);
        return;
    }
    // Ta sama powloka - przejdz do katalogu panelu (o ile nic w niej nie dziala).
    const QString inner = shellDir(path);
    if (!busy())
        sendText(QStringLiteral("\x15 cd -- %1\n").arg(shellQuote(inner))); // Ctrl+U czysci wpisana linie
    focusTerminal();
}

void TerminalWidget::start(const QString &path)
{
    stop();

    QString container, inner;
    QString startDir = QDir::homePath();
    QString program;
    QStringList args;
    const QString key = Remote::keyOf(path);
    if (Vfs::parseDocker(path, &container, &inner)) {
        const int colon = container.indexOf(':');
        const QString name = colon > 0 ? container.mid(colon + 1) : container;
        const QStringList dockerArgs = {QStringLiteral("exec"), QStringLiteral("-it"), QStringLiteral("-w"), inner, name,
                                        QStringLiteral("sh"), QStringLiteral("-c"),
                                        QStringLiteral("command -v bash >/dev/null && exec bash || exec sh")};
        if (key.isEmpty()) {
            program = QStandardPaths::findExecutable(QStringLiteral("docker"));
            args = dockerArgs;
        } else { // kontener na maszynie zdalnej
            QStringList quoted;
            for (const QString &a : dockerArgs)
                quoted << shellQuote(a);
            program = QStandardPaths::findExecutable(QStringLiteral("ssh"));
            args = Remote::sshArgs(key, true) + QStringList{QStringLiteral("docker ") + quoted.join(' ')};
        }
    } else if (!key.isEmpty()) {
        // Powloka na maszynie zdalnej, w katalogu panelu - przez istniejace polaczenie SSH
        program = QStandardPaths::findExecutable(QStringLiteral("ssh"));
        args = Remote::sshArgs(key, true)
               + QStringList{QStringLiteral("cd -- %1 2>/dev/null; exec \"${SHELL:-/bin/sh}\" -l")
                                 .arg(shellQuote(Remote::remotePath(path)))};
    } else {
        startDir = path;
    }
    m_context = contextOf(path);

    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (!QFontInfo(mono).fixedPitch()) { // terminal wymaga czcionki o stalej szerokosci
        mono.setFamily(QStringLiteral("Monospace"));
        mono.setStyleHint(QFont::TypeWriter);
    }

    m_quick = new TermQuickWidget(this);
    m_quick->setResizeMode(QQuickWidget::SizeRootObjectToView);
    m_quick->setFocusPolicy(Qt::StrongFocus);
    QQmlContext *ctx = m_quick->rootContext();
    ctx->setContextProperty(QStringLiteral("startDir"), startDir);
    ctx->setContextProperty(QStringLiteral("shellProg"), program);
    ctx->setContextProperty(QStringLiteral("shellArgs"), args);
    ctx->setContextProperty(QStringLiteral("schemeName"), dark ? QStringLiteral("BreezeModified") : QStringLiteral("BlackOnWhite"));
    ctx->setContextProperty(QStringLiteral("fontFamily"), mono.family());
    ctx->setContextProperty(QStringLiteral("fontSize"), mono.pointSizeF() > 0 ? mono.pointSizeF() : 10.0);
    m_quick->setSource(QUrl(QStringLiteral("qrc:/terminal.qml")));

    if (m_quick->status() != QQuickWidget::Ready || !m_quick->rootObject()) {
        QStringList errs;
        for (const QQmlError &e : m_quick->errors())
            errs << e.toString();
        delete m_quick;
        m_quick = nullptr;
        auto *err = new QLabel(tr("Nie udało się uruchomić terminala.\n"
                                  "Potrzebny pakiet: qml-module-termwidget\n\n%1").arg(errs.join('\n')), this);
        err->setWordWrap(true);
        err->setAlignment(Qt::AlignCenter);
        m_layout->addWidget(err);
        return;
    }

    m_session = m_quick->rootObject()->findChild<QObject *>(QStringLiteral("session"));
    if (m_session)
        connect(m_session, SIGNAL(finished()), this, SLOT(onSessionFinished()));
    m_quick->installEventFilter(this);
    m_layout->addWidget(m_quick);
    focusTerminal();
}

void TerminalWidget::stop()
{
    m_session = nullptr;
    // usun wszystko (tez ewentualny komunikat o bledzie)
    while (QLayoutItem *it = m_layout->takeAt(0)) {
        if (QWidget *w = it->widget())
            w->deleteLater();
        delete it;
    }
    m_quick = nullptr;
}

void TerminalWidget::onSessionFinished()
{
    stop();
    emit finished();
}

void TerminalWidget::focusTerminal()
{
    if (!m_quick)
        return;
    m_quick->setFocus(Qt::OtherFocusReason);
    if (QQuickItem *root = m_quick->rootObject())
        root->forceActiveFocus();
}

bool TerminalWidget::hasTerminalFocus() const
{
    return m_quick && m_quick->hasFocus();
}

void TerminalWidget::sendText(const QString &text)
{
    if (m_session)
        QMetaObject::invokeMethod(m_session, "sendText", Q_ARG(QString, text));
}

bool TerminalWidget::busy() const
{
    // W kontenerze procesem terminala jest zawsze "docker exec", wiec tego nie da sie sprawdzic.
    if (m_context.startsWith(QLatin1String("docker:")))
        return false;
    return m_session && m_session->property("hasActiveProcess").toBool();
}

bool TerminalWidget::eventFilter(QObject *obj, QEvent *event)
{
    if (obj == m_quick) {
        if (event->type() == QEvent::ShortcutOverride) {
            // Gdy terminal ma fokus, klawisze (Ctrl+C, F-klawisze w mc/htop, Delete...)
            // ida do terminala, a nie do skrotow okna. Wyjatki: przelaczanie i chowanie terminala.
            auto *ke = static_cast<QKeyEvent *>(event);
            const bool ctrl = ke->modifiers() & Qt::ControlModifier;
            const bool reserved = ctrl && (ke->key() == Qt::Key_Tab || ke->key() == Qt::Key_Backtab
                                           || ke->key() == Qt::Key_F9);
            if (!reserved)
                event->accept();
        } else if (event->type() == QEvent::FocusIn) {
            emit focusEntered();
        }
    }
    return QWidget::eventFilter(obj, event);
}
