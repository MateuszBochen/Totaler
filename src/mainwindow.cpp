#include "mainwindow.h"
#include "remote.h"
#include "searchdialog.h"
#include "filemanager1.h"
#include "appfinder.h"
#include "docker.h"
#include "filepanel.h"
#include "fileops.h"
#include "settingsdialog.h"
#include "sshconnect.h"

#include <QAction>
#include <QApplication>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QDBusMessage>
#include <QDBusConnectionInterface>
#include <QDBusConnection>
#include <QTimer>
#include <QClipboard>
#include <QCloseEvent>
#include <QCursor>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QGuiApplication>
#include <QToolButton>
#include <QMessageBox>
#include <QMimeData>
#include <QMimeDatabase>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QStatusBar>
#include <QUrl>
#include <QVBoxLayout>

bool g_restartRequested = false;

static const char *kPathsMime = "application/x-totaler-paths";

// Usuwanie trwale - lokalnie albo w kontenerze
static bool removeAny(const QString &path, QString *error)
{
    if (Vfs::isDocker(path))
        return Docker::remove(path, error);
    if (Remote::isRemote(path))
        return Remote::remove(path, error); // rm na maszynie - szybciej niz przez sshfs
    return FileOps::removePath(path);
}

// "plik (kopia).txt" - wolna nazwa przy kopiowaniu w tym samym katalogu
static QString uniqueCopyNameAny(const QString &path)
{
    if (!Vfs::isDocker(path))
        return FileOps::uniqueCopyName(path);
    const QString dir = Vfs::parentOf(path);
    const QString name = Vfs::fileName(path);
    const int dot = name.lastIndexOf('.');
    const QString ext = dot > 0 ? name.mid(dot) : QString();
    const QString base = name.left(name.size() - ext.size());
    for (int n = 1;; ++n) {
        const QString c = Vfs::join(dir, base + (n == 1 ? QStringLiteral(" (kopia)") : QStringLiteral(" (kopia %1)").arg(n)) + ext);
        if (!Vfs::exists(c))
            return c;
    }
}

// Sciezka wpisana przez uzytkownika: bezwzgledna, docker:// albo wzgledna do katalogu panelu
// Cel kopiowania wpisany przez uzytkownika. Pole startuje ze sciezka drugiego panelu, wiec
// "/x" i "~/x" oznaczaja sciezki na maszynie drugiego panelu (targetCtx); "serwer:/x" - na
// wskazanej maszynie; nazwa bez "/" na poczatku - wzgledem katalogu zrodlowego (base).
static QString resolvePath(const QString &base, const QString &targetCtx, const QString &input)
{
    const QString t = Remote::fromInput(input, targetCtx);
    if (Vfs::isDocker(t) || t.startsWith('/'))
        return Vfs::clean(t);
    return Vfs::clean(Vfs::join(base, t));
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("Totaler"));

    m_left = new FilePanel(this);
    m_left->setObjectName(QStringLiteral("left"));
    m_right = new FilePanel(this);
    m_right->setObjectName(QStringLiteral("right"));
    m_active = m_left;

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->addWidget(m_left);
    m_splitter->addWidget(m_right);
    m_splitter->setChildrenCollapsible(false);

    // --- Akcje i skroty (bez paska menu - dzialaja z poziomu okna) ---
    QAction *aView = addCommand(tr("Otwórz"), {QKeySequence(Qt::Key_F3)}, &MainWindow::openCurrent, QStringLiteral("document-open"));
    QAction *aEdit = addCommand(tr("Edytuj"), {QKeySequence(Qt::Key_F4)}, &MainWindow::openCurrent, QStringLiteral("document-edit"));
    m_aCopy   = addCommand(tr("Kopiuj do drugiego panelu"), {QKeySequence(Qt::Key_F5)}, &MainWindow::copyItems, QStringLiteral("edit-copy"));
    m_aMove   = addCommand(tr("Przenieś do drugiego panelu"), {QKeySequence(Qt::Key_F6)}, &MainWindow::moveItems, QStringLiteral("go-next"));
    m_aRename = addCommand(tr("Zmień nazwę"), {QKeySequence(Qt::Key_F2), QKeySequence(Qt::SHIFT + Qt::Key_F6)}, &MainWindow::renameItem, QStringLiteral("edit-rename"));
    m_aMkdir  = addCommand(tr("Nowy katalog"), {QKeySequence(Qt::Key_F7)}, &MainWindow::makeDir, QStringLiteral("folder-new"));
    m_aMkfile = addCommand(tr("Nowy plik"), {QKeySequence(Qt::SHIFT + Qt::Key_F4)}, &MainWindow::makeFile, QStringLiteral("document-new"));
    m_aTrash  = addCommand(tr("Przenieś do kosza"), {QKeySequence(Qt::Key_F8), QKeySequence(Qt::Key_Delete)}, &MainWindow::trashItems, QStringLiteral("user-trash"));
    m_aDelete = addCommand(tr("Usuń trwale"), {QKeySequence(Qt::SHIFT + Qt::Key_Delete), QKeySequence(Qt::SHIFT + Qt::Key_F8)}, &MainWindow::deleteItemsPermanently, QStringLiteral("edit-delete"));
    m_aProps  = addCommand(tr("Właściwości"), {QKeySequence(Qt::ALT + Qt::Key_Return), QKeySequence(Qt::ALT + Qt::Key_Enter)}, &MainWindow::showProperties, QStringLiteral("document-properties"));
    QAction *aQuit = addCommand(tr("Zakończ"), {QKeySequence(Qt::ALT + Qt::Key_F4), QKeySequence(Qt::Key_F10)}, &MainWindow::quitApp, QStringLiteral("application-exit"));

    m_aClipCut  = addCommand(tr("Wytnij"), {QKeySequence::Cut}, &MainWindow::clipboardCut, QStringLiteral("edit-cut"));
    m_aClipCopy = addCommand(tr("Kopiuj"), {QKeySequence::Copy}, &MainWindow::clipboardCopy, QStringLiteral("edit-copy"));
    m_aPaste    = addCommand(tr("Wklej"), {QKeySequence::Paste}, &MainWindow::clipboardPaste, QStringLiteral("edit-paste"));
    m_aCopyPath = addCommand(tr("Kopiuj ścieżkę"), {QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_C)}, &MainWindow::copyPathToClipboard, QStringLiteral("edit-copy-path"));
    m_aTerminal = addCommand(tr("Terminal tutaj"), {QKeySequence(Qt::Key_F9)}, &MainWindow::openEmbeddedTerminal, QStringLiteral("utilities-terminal"));
    m_aTerminalExt = addCommand(tr("Terminal w osobnym oknie"), {QKeySequence(Qt::SHIFT + Qt::Key_F9)}, &MainWindow::openTerminal, QStringLiteral("utilities-terminal"));
    addCommand(tr("Pokaż/schowaj terminal"), {QKeySequence(Qt::CTRL + Qt::Key_F9)}, &MainWindow::toggleTerminal);
    QAction *aTermSwitch = addCommand(tr("Lista / terminal"), {QKeySequence(Qt::CTRL + Qt::Key_Tab)}, &MainWindow::switchTerminalFocus);
    aTermSwitch->setShortcutContext(Qt::WindowShortcut);

    m_hiddenAction = new QAction(tr("Pokaż ukryte pliki"), this);
    m_hiddenAction->setCheckable(true);
    m_hiddenAction->setShortcut(QKeySequence(Qt::CTRL + Qt::Key_H));
    addAction(m_hiddenAction);
    connect(m_hiddenAction, &QAction::toggled, this, [this](bool on) {
        m_left->setShowHidden(on);
        m_right->setShowHidden(on);
        m_settings.showHidden = on;
        m_settings.save();
    });
    m_aRefresh  = addCommand(tr("Odśwież"), {QKeySequence(Qt::CTRL + Qt::Key_R), QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_R)}, &MainWindow::refreshAll, QStringLiteral("view-refresh"));
    m_aSettings = addCommand(tr("Ustawienia..."), {QKeySequence(Qt::CTRL + Qt::Key_Comma)}, &MainWindow::showSettings, QStringLiteral("configure"));
    addCommand(tr("Zamień panele"), {QKeySequence(Qt::CTRL + Qt::Key_U)}, &MainWindow::swapPanels);
    addCommand(tr("Ten sam katalog w drugim panelu"), {QKeySequence(Qt::ALT + Qt::Key_Equal)}, &MainWindow::sameDir);
    m_aSearch = addCommand(tr("Szukaj plików..."), {QKeySequence(Qt::CTRL + Qt::Key_F), QKeySequence(Qt::ALT + Qt::Key_F7)},
                           &MainWindow::showSearch, QStringLiteral("edit-find"));
    QAction *aDrivesL = new QAction(this);
    aDrivesL->setShortcut(QKeySequence(Qt::ALT + Qt::Key_F1));
    addAction(aDrivesL);
    connect(aDrivesL, &QAction::triggered, this, [this]() { m_left->showDriveMenu(); });
    QAction *aDrivesR = new QAction(this);
    aDrivesR->setShortcut(QKeySequence(Qt::ALT + Qt::Key_F2));
    addAction(aDrivesR);
    connect(aDrivesR, &QAction::triggered, this, [this]() { m_right->showDriveMenu(); });

    // --- Dolny pasek z przyciskami F ---
    auto *bar = new QWidget(this);
    auto *barLay = new QHBoxLayout(bar);
    barLay->setContentsMargins(2, 0, 2, 2);
    barLay->setSpacing(2);
    const QList<QPair<QString, QAction *>> buttons = {
        {tr("F2 Nazwa"), m_aRename}, {tr("F3 Podgląd"), aView}, {tr("F4 Edycja"), aEdit},
        {tr("F5 Kopiuj"), m_aCopy}, {tr("F6 Przenieś"), m_aMove}, {tr("F7 Katalog"), m_aMkdir},
        {tr("F8 Usuń"), m_aTrash}, {tr("F9 Terminal"), m_aTerminal}, {tr("Alt+F4 Wyjście"), aQuit},
    };
    for (const auto &b : buttons) {
        auto *btn = new QPushButton(b.first, bar);
        btn->setFocusPolicy(Qt::NoFocus);
        if (b.second == m_aTerminal) {
            // Klik = terminal pod lista, Shift+klik = osobne okno (jak F9 / Shift+F9)
            btn->setToolTip(tr("F9: terminal pod listą\nShift+F9 / Shift+klik: osobne okno"));
            connect(btn, &QPushButton::clicked, this, [this]() {
                if (QApplication::queryKeyboardModifiers() & Qt::ShiftModifier)
                    m_aTerminalExt->trigger();
                else
                    m_aTerminal->trigger();
            });
        } else {
            connect(btn, &QPushButton::clicked, b.second, &QAction::trigger);
        }
        barLay->addWidget(btn, 1);
    }
    auto *settingsBtn = new QToolButton(bar);
    settingsBtn->setIcon(QIcon::fromTheme(QStringLiteral("configure"), QIcon::fromTheme(QStringLiteral("preferences-system"))));
    settingsBtn->setToolTip(tr("Ustawienia (Ctrl+,)"));
    settingsBtn->setAutoRaise(true);
    settingsBtn->setFocusPolicy(Qt::NoFocus);
    connect(settingsBtn, &QToolButton::clicked, m_aSettings, &QAction::trigger);
    barLay->addWidget(settingsBtn);

    auto *central = new QWidget(this);
    auto *lay = new QVBoxLayout(central);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    lay->addWidget(m_splitter, 1);
    lay->addWidget(bar);
    setCentralWidget(central);

    for (FilePanel *p : {m_left, m_right}) {
        connect(p, &FilePanel::activated, this, &MainWindow::setActivePanel);
        connect(p, &FilePanel::switchRequested, this, [this]() { other()->focusView(); });
        connect(p, &FilePanel::contextMenuRequested, this, &MainWindow::showContextMenu);
        connect(p, &FilePanel::unmountRequested, this, &MainWindow::unmountDrive);
        connect(p, &FilePanel::connectRequested, this, &MainWindow::connectSite);
        connect(p, &FilePanel::addMediumRequested, this, &MainWindow::addMedium);
        connect(p, &FilePanel::manageConnectionsRequested, this, &MainWindow::manageConnections);
        connect(p, &FilePanel::disconnectRequested, this, [this](FilePanel *, const QString &key) { disconnectMachine(key); });
        connect(p, &FilePanel::connectionLost, this, [this](FilePanel *, const QString &key) { connectionLost(key); });
        connect(p, &FilePanel::filesDropped, this, &MainWindow::handleDrop);
    }

    // --- Przywrocenie stanu ---
    m_settings = AppSettings::load();
    QSettings s;
    m_hiddenAction->setChecked(m_settings.showHidden);
    m_left->setShowHidden(m_settings.showHidden);
    m_right->setShowHidden(m_settings.showHidden);
    // Maszyna zdalna z poprzedniej sesji, ktora juz nie jest polaczona - po cichu katalog domowy
    auto restorePath = [](const QString &saved) {
        const QString key = Remote::keyOf(saved);
        return key.isEmpty() || Remote::alive(key) ? saved : QDir::homePath();
    };
    if (!m_left->setPath(restorePath(s.value("leftPath", QDir::homePath()).toString())))
        m_left->setPath(QDir::homePath());
    if (!m_right->setPath(restorePath(s.value("rightPath", QDir::homePath()).toString())))
        m_right->setPath(QDir::homePath());
    if (!m_settings.rememberGeometry || !restoreGeometry(s.value("geometry").toByteArray()))
        resize(m_settings.defaultSize);
    m_splitter->restoreState(s.value("splitter").toByteArray());
    m_left->restoreColumns();
    m_right->restoreColumns();
    setWindowOpacity(m_settings.opacity / 100.0);

    setActivePanel(m_left);
    m_left->focusView();
}

QAction *MainWindow::addCommand(const QString &text, const QList<QKeySequence> &keys,
                                void (MainWindow::*slot)(), const QString &icon)
{
    QAction *a = new QAction(text, this);
    addAction(a); // skrot dziala w calym oknie
    if (!icon.isEmpty())
        a->setIcon(QIcon::fromTheme(icon));
    a->setShortcuts(keys);
    connect(a, &QAction::triggered, this, slot);
    return a;
}

FilePanel *MainWindow::other() const
{
    return m_active == m_left ? m_right : m_left;
}

void MainWindow::setActivePanel(FilePanel *p)
{
    m_active = p;
    m_left->setActive(p == m_left);
    m_right->setActive(p == m_right);
}

namespace {

// KWin (KDE) blokuje wyciaganie okna na wierzch, gdy program nie ma tokenu aktywacji
// (np. "Pokaz w folderze" z przegladarki). Skrypt KWin aktywuje okno tego procesu.
void activateViaKWin()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()->isServiceRegistered(QStringLiteral("org.kde.KWin")))
        return;

    static QTemporaryFile *script = nullptr;
    if (!script) {
        script = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/totaler-activate-XXXXXX.js"), qApp);
        if (!script->open())
            return;
        const QByteArray js = QByteArrayLiteral(
            "var list = workspace.windowList ? workspace.windowList() : workspace.clientList();\n"
            "for (var i = 0; i < list.length; ++i) {\n"
            "    var w = list[i];\n"
            "    if (w.pid !== PID || !w.normalWindow) continue;\n"
            "    if (w.minimized) w.minimized = false;\n"
            "    if ('activeWindow' in workspace) workspace.activeWindow = w; else workspace.activeClient = w;\n"
            "    break;\n"
            "}\n").replace("PID", QByteArray::number(QCoreApplication::applicationPid()));
        script->write(js);
        script->flush();
    }

    const QString name = QStringLiteral("totaler-activate-%1").arg(QCoreApplication::applicationPid());
    auto call = [&](const QString &path, const QString &iface, const QString &method, const QVariantList &args = {}) {
        QDBusMessage m = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), path, iface, method);
        m.setArguments(args);
        return bus.call(m, QDBus::Block, 2000);
    };
    const QString scripting = QStringLiteral("org.kde.kwin.Scripting");
    call(QStringLiteral("/Scripting"), scripting, QStringLiteral("unloadScript"), {name});
    const QDBusMessage r = call(QStringLiteral("/Scripting"), scripting, QStringLiteral("loadScript"), {script->fileName(), name});
    if (r.type() != QDBusMessage::ReplyMessage || r.arguments().isEmpty())
        return;
    const int id = r.arguments().first().toInt();
    if (id < 0)
        return;
    // KWin 6: /Scripting/ScriptN, KWin 5: /N
    if (call(QStringLiteral("/Scripting/Script%1").arg(id), QStringLiteral("org.kde.kwin.Script"), QStringLiteral("run")).type()
        != QDBusMessage::ReplyMessage)
        call(QStringLiteral("/%1").arg(id), QStringLiteral("org.kde.kwin.Script"), QStringLiteral("run"));
    QTimer::singleShot(1000, qApp, [name]() {
        QDBusMessage m = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/Scripting"),
                                                        QStringLiteral("org.kde.kwin.Scripting"), QStringLiteral("unloadScript"));
        m.setArguments({name});
        QDBusConnection::sessionBus().call(m, QDBus::NoBlock);
    });
}

}

void MainWindow::bringToFront()
{
    if (isMinimized())
        showNormal();
    show();
    raise();
    activateWindow();
    activateViaKWin();
    update(); // odswiez od razu, takze gdy okno jest czesciowo zasloniete
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    QSettings s;
    s.setValue("leftPath", m_left->currentPath());
    s.setValue("rightPath", m_right->currentPath());
    s.setValue("geometry", saveGeometry());
    s.setValue("splitter", m_splitter->saveState());
    m_left->saveColumns();
    m_right->saveColumns();
    event->accept();
}

QStringList MainWindow::sources() const
{
    QStringList src = active()->selectedPaths();
    if (src.isEmpty()) {
        const QString cur = active()->currentFilePath();
        if (!cur.isEmpty())
            src << cur;
    }
    return src;
}

// ---------------------------------------------------------------------------
// Menu kontekstowe
// ---------------------------------------------------------------------------

void MainWindow::showContextMenu(FilePanel *panel, const QPoint &globalPos, bool onItem)
{
    setActivePanel(panel);
    panel->focusView();

    QMenu menu(this);
    const QStringList files = onItem ? sources() : QStringList();
    const bool single = files.size() == 1;
    const QMimeData *clip = QApplication::clipboard()->mimeData();
    const bool canPaste = clip && (clip->hasUrls() || clip->hasFormat(QLatin1String(kPathsMime)));
    const bool singleDir = single && Vfs::isDir(files.first());

    QMenu *newMenu = new QMenu(tr("Utwórz nowy"), &menu);
    newMenu->setIcon(QIcon::fromTheme(QStringLiteral("document-new")));
    newMenu->addAction(m_aMkdir);
    newMenu->addAction(m_aMkfile);

    if (onItem && !files.isEmpty()) {
        QAction *open = menu.addAction(QIcon::fromTheme(QStringLiteral("document-open")), tr("Otwórz"));
        QFont f = open->font();
        f.setBold(true);
        open->setFont(f);
        connect(open, &QAction::triggered, this, [this, files, singleDir]() {
            if (singleDir) {
                active()->setPath(files.first());
                return;
            }
            for (const QString &p : files) {
                QString err;
                if (!Vfs::openFile(p, &err) && !err.isEmpty())
                    QMessageBox::warning(this, tr("Otwórz"), err);
            }
        });
        addOpenWithMenu(&menu, files);
        if (singleDir) {
            const QString dir = files.first();
            menu.addAction(QIcon::fromTheme(QStringLiteral("view-split-left-right")), tr("Otwórz w drugim panelu"),
                           this, [this, dir]() { other()->setPath(dir); });
        }
        menu.addSeparator();
        menu.addAction(m_aClipCut);
        menu.addAction(m_aClipCopy);
        menu.addAction(m_aPaste);
        m_aPaste->setEnabled(canPaste);
        menu.addSeparator();
        menu.addAction(m_aCopy);
        menu.addAction(m_aMove);
        menu.addSeparator();
        if (single)
            menu.addAction(m_aRename);
        menu.addAction(m_aTrash);
        menu.addAction(m_aDelete);
        menu.addSeparator();
        menu.addAction(m_aCopyPath);
        menu.addAction(m_aTerminal);
        menu.addAction(m_aTerminalExt);
        menu.addMenu(newMenu);
        menu.addSeparator();
        menu.addAction(m_aProps);
    } else {
        menu.addMenu(newMenu);
        menu.addAction(m_aPaste);
        m_aPaste->setEnabled(canPaste);
        menu.addSeparator();
        menu.addAction(m_aTerminal);
        menu.addAction(m_aTerminalExt);
        menu.addAction(m_aCopyPath);
        menu.addSeparator();
        menu.addAction(m_hiddenAction);
        menu.addAction(m_aRefresh);
        menu.addSeparator();
        menu.addAction(m_aProps);
        menu.addAction(m_aSettings);
    }

    menu.exec(globalPos);
    m_aPaste->setEnabled(true); // skrot Ctrl+V ma dzialac zawsze
}

void MainWindow::addOpenWithMenu(QMenu *menu, const QStringList &files)
{
    QMenu *sub = menu->addMenu(QIcon::fromTheme(QStringLiteral("system-run")), tr("Otwórz za pomocą"));
    const QList<DesktopApp> apps = AppFinder::appsFor(files.first());
    for (int i = 0; i < apps.size() && i < 25; ++i) {
        const DesktopApp app = apps[i];
        QAction *a = sub->addAction(app.icon(), i == 0 ? tr("%1 (domyślna)").arg(app.name) : app.name);
        connect(a, &QAction::triggered, this, [this, app, files]() {
            const QStringList local = localCopies(files);
            if (local.isEmpty())
                return;
            if (!AppFinder::launch(app, local))
                QMessageBox::warning(this, tr("Otwórz za pomocą"), tr("Nie udało się uruchomić %1").arg(app.name));
        });
    }
    if (!apps.isEmpty())
        sub->addSeparator();
    sub->addAction(tr("Inny program..."), this, [this, files]() {
        bool ok = false;
        const QString cmd = QInputDialog::getText(this, tr("Otwórz za pomocą"),
                                                  tr("Polecenie (plik zostanie dopisany na końcu):"),
                                                  QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || cmd.isEmpty())
            return;
        const QStringList local = localCopies(files);
        if (!local.isEmpty() && !AppFinder::launchCommand(cmd, local))
            QMessageBox::warning(this, tr("Otwórz za pomocą"), tr("Nie udało się uruchomić: %1").arg(cmd));
    });
}

QStringList MainWindow::localCopies(const QStringList &files)
{
    QStringList out;
    for (const QString &f : files) {
        if (!Vfs::isDocker(f)) {
            out << f;
            continue;
        }
        QString err;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const QString local = Docker::fetchToTemp(f, &err);
        QApplication::restoreOverrideCursor();
        if (local.isEmpty()) {
            QMessageBox::warning(this, tr("Docker"), tr("Nie udało się pobrać %1:\n%2").arg(f, err));
            return {};
        }
        out << local;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Operacje na plikach
// ---------------------------------------------------------------------------

void MainWindow::openCurrent()
{
    const QString p = active()->currentFilePath();
    if (p.isEmpty())
        return;
    if (Vfs::isDir(p)) {
        active()->setPath(p);
        return;
    }
    QString err;
    if (!Vfs::openFile(p, &err) && !err.isEmpty())
        QMessageBox::warning(this, tr("Otwórz"), err);
}

void MainWindow::transfer(bool move)
{
    const QStringList src = sources();
    if (src.isEmpty())
        return;

    const QString title = move ? tr("Przenieś") : tr("Kopiuj");
    const QString what = src.size() == 1 ? QStringLiteral("\"%1\"").arg(Vfs::fileName(src.first()))
                                         : tr("%1 elementów").arg(src.size());
    bool ok = false;
    const QString shown = Remote::displayPath(other()->currentPath()); // "serwer:/x" zamiast /run/user/...
    const QString target = QInputDialog::getText(this, title, tr("%1 %2 do:").arg(title, what),
                                                 QLineEdit::Normal, shown, &ok).trimmed();
    if (!ok || target.isEmpty())
        return;
    const QString dest = target == shown ? other()->currentPath()
                                         : resolvePath(active()->currentPath(), other()->currentPath(), target);
    doTransfer(src, dest, move, title);
}

void MainWindow::doTransfer(const QStringList &src, const QString &target, bool move, const QString &title)
{
    const QString tgt = Vfs::isDocker(target) ? Vfs::clean(target) : QFileInfo(target).absoluteFilePath();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool intoDir = Vfs::isDir(tgt);
    QApplication::restoreOverrideCursor();
    if (!intoDir && src.size() > 1) {
        QMessageBox::warning(this, title, tr("Katalog docelowy nie istnieje:\n%1").arg(tgt));
        return;
    }

    QProgressDialog progress(title + QStringLiteral("..."), tr("Anuluj"), 0, src.size(), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(400);

    bool yesToAll = false;
    QStringList errors;
    for (int i = 0; i < src.size(); ++i) {
        progress.setValue(i);
        if (progress.wasCanceled())
            break;

        const QString s = Vfs::isDocker(src[i]) ? Vfs::clean(src[i]) : QFileInfo(src[i]).absoluteFilePath();
        QString d = intoDir ? Vfs::join(tgt, Vfs::fileName(s)) : tgt;
        if (Vfs::clean(s) == Vfs::clean(d)) {
            if (move)
                continue;
            d = uniqueCopyNameAny(d); // kopia w tym samym katalogu
        }
        const bool viaDocker = Vfs::isDocker(s) || Vfs::isDocker(d);
        // Oba po tej samej maszynie zdalnej: cp/mv na niej, bez przesylania danych tutaj i z powrotem
        const bool sameRemote = !viaDocker && Remote::isRemote(s) && Remote::keyOf(s) == Remote::keyOf(d);
        if ((Vfs::clean(d) + '/').startsWith(Vfs::clean(s) + '/') && Vfs::isDir(s)) {
            errors << tr("%1: nie można skopiować katalogu do niego samego").arg(s);
            continue;
        }

        if (!yesToAll && Vfs::exists(d)) {
            // Najpierw okno postepu, pytanie o nadpisanie nad nim (a nie odwrotnie)
            if (!progress.isVisible()) {
                progress.show();
                QApplication::processEvents();
            }
            const auto r = QMessageBox::question(&progress, title, tr("\"%1\" już istnieje. Nadpisać?").arg(Remote::displayPath(d)),
                QMessageBox::Yes | QMessageBox::YesToAll | QMessageBox::No | QMessageBox::Cancel,
                QMessageBox::No);
            if (r == QMessageBox::Cancel)
                break;
            if (r == QMessageBox::No)
                continue;
            if (r == QMessageBox::YesToAll)
                yesToAll = true;
        }

        bool done;
        QString err;
        if (viaDocker)
            done = move ? Docker::move(s, d, &progress, &err) : Docker::copy(s, d, &progress, &err);
        else if (sameRemote)
            done = move ? Remote::move(s, d, &progress, &err) : Remote::copy(s, d, &progress, &err);
        else
            done = move ? FileOps::movePath(s, d, &progress) : FileOps::copyPath(s, d, &progress);
        if (progress.wasCanceled())
            break;
        if (!done)
            errors << (err.isEmpty() ? s : QStringLiteral("%1: %2").arg(s, err));
    }
    progress.setValue(src.size());

    active()->clearSelection();
    refreshNonLocal();
    if (!errors.isEmpty())
        QMessageBox::warning(this, title, tr("Nie udało się:\n%1").arg(errors.join('\n')));
}

// W kontenerze i na maszynie zdalnej nie ma powiadomien o zmianach - odswiez panele recznie.
// sshfs pamieta liste katalogu przez sekunde - zmiany zrobione poleceniem na maszynie
// widac dopiero potem, wiec panele zdalne odswiezaja sie jeszcze raz.
void MainWindow::refreshNonLocal()
{
    for (FilePanel *p : {m_left, m_right}) {
        const QString path = p->currentPath();
        if (Vfs::isDocker(path) || Remote::isRemote(path))
            p->refresh();
        if (Remote::isRemote(path)) {
            QPointer<FilePanel> panel(p);
            QTimer::singleShot(2100, this, [panel, path]() {
                if (panel && panel->currentPath() == path)
                    panel->refresh();
            });
        }
    }
}

void MainWindow::makeDir()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Nowy katalog"), tr("Nazwa katalogu:"),
                                               QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    QString err;
    const bool ok2 = Vfs::isDocker(active()->currentPath())
        ? Docker::makeDir(Vfs::join(active()->currentPath(), name), &err)
        : QDir(active()->currentPath()).mkpath(name);
    if (!ok2) {
        QMessageBox::warning(this, tr("Nowy katalog"), tr("Nie można utworzyć katalogu \"%1\"\n%2").arg(name, err));
        return;
    }
    active()->selectName(name.section('/', 0, 0, QString::SectionSkipEmpty));
}

void MainWindow::makeFile()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Nowy plik"), tr("Nazwa pliku:"),
                                               QLineEdit::Normal, tr("nowy.txt"), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    if (Vfs::isDocker(active()->currentPath())) {
        QString err;
        if (!Docker::makeFile(Vfs::join(active()->currentPath(), name), &err)) {
            QMessageBox::warning(this, tr("Nowy plik"), tr("Nie można utworzyć pliku \"%1\":\n%2").arg(name, err));
            return;
        }
        active()->selectName(name);
        return;
    }
    QFile f(QDir(active()->currentPath()).filePath(name));
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        QMessageBox::warning(this, tr("Nowy plik"), tr("Nie można utworzyć pliku \"%1\":\n%2").arg(name, f.errorString()));
        return;
    }
    f.close();
    active()->selectName(name);
}

void MainWindow::deleteItems(bool permanent)
{
    const QStringList src = sources();
    if (src.isEmpty())
        return;

    const QString what = src.size() == 1 ? QStringLiteral("\"%1\"").arg(Vfs::fileName(src.first()))
                                         : tr("%1 elementów").arg(src.size());
    if (!permanent && Vfs::isDocker(src.first()))
        permanent = true; // w kontenerze nie ma kosza
    const QString question = permanent ? tr("Usunąć TRWALE %1?").arg(what)
                                       : tr("Przenieść do kosza %1?").arg(what);
    if (QMessageBox::question(this, tr("Usuń"), question) != QMessageBox::Yes)
        return;

    QStringList errors, noTrash;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    for (const QString &p : src) {
        if (permanent) {
            QString err;
            if (!removeAny(p, &err))
                errors << (err.isEmpty() ? p : QStringLiteral("%1: %2").arg(p, err));
        } else if (Remote::isRemote(p)) {
            QString err;
            if (!Remote::trash(p, &err)) // kosz na maszynie zdalnej (gio), jesli jest
                noTrash << p;
        } else if (!QFile::moveToTrash(p)) {
            noTrash << p; // np. pendrive bez kosza
        }
    }
    QApplication::restoreOverrideCursor();
    if (!noTrash.isEmpty()
        && QMessageBox::question(this, tr("Usuń"),
               tr("Tych elementów nie można przenieść do kosza:\n%1\n\nUsunąć je TRWALE?")
                   .arg(noTrash.join('\n'))) == QMessageBox::Yes) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        for (const QString &p : noTrash) {
            QString err;
            if (!removeAny(p, &err))
                errors << (err.isEmpty() ? p : QStringLiteral("%1: %2").arg(p, err));
        }
        QApplication::restoreOverrideCursor();
    }
    active()->clearSelection();
    refreshNonLocal();
    if (!errors.isEmpty())
        QMessageBox::warning(this, tr("Usuń"), tr("Nie udało się usunąć:\n%1").arg(errors.join('\n')));
}

void MainWindow::renameItem()
{
    const QString p = active()->currentFilePath();
    if (p.isEmpty())
        return;
    const QString oldName = Vfs::fileName(p);
    bool ok = false;
    const QString newName = QInputDialog::getText(this, tr("Zmień nazwę"), tr("Nowa nazwa:"),
                                                  QLineEdit::Normal, oldName, &ok).trimmed();
    if (!ok || newName.isEmpty() || newName == oldName)
        return;
    const QString dirPath = active()->currentPath();
    const QString newPath = Vfs::join(dirPath, newName);
    if (Vfs::exists(newPath)) {
        QMessageBox::warning(this, tr("Zmień nazwę"), tr("\"%1\" już istnieje.").arg(newName));
        return;
    }
    QString err;
    const bool renamed = Vfs::isDocker(dirPath) ? Docker::rename(p, newPath, &err)
                                                : QDir(dirPath).rename(oldName, newName);
    if (!renamed) {
        QMessageBox::warning(this, tr("Zmień nazwę"), tr("Nie udało się zmienić nazwy.\n%1").arg(err));
        return;
    }
    active()->selectName(newName);
}

void MainWindow::swapPanels()
{
    const QString l = m_left->currentPath();
    m_left->setPath(m_right->currentPath());
    m_right->setPath(l);
}

void MainWindow::sameDir()
{
    other()->setPath(active()->currentPath());
}

void MainWindow::refreshAll()
{
    m_left->refresh();
    m_right->refresh();
    DriveManager::instance()->refresh();
    statusBar()->showMessage(tr("Odświeżono"), 1500);
}

void MainWindow::quitApp()
{
    close();
}

void MainWindow::showSettings()
{
    SettingsDialog dlg(m_settings, this);
    if (dlg.exec() != QDialog::Accepted)
        return;

    const AppSettings old = m_settings;
    m_settings = dlg.result();
    m_settings.save();
    FileManager1::setActivation(m_settings.fileManagerService);

    if (m_settings.defaultSize != old.defaultSize) {
        if (isMaximized() || isFullScreen())
            showNormal();
        resize(m_settings.defaultSize);
    }
    m_hiddenAction->setChecked(m_settings.showHidden);
    setWindowOpacity(m_settings.opacity / 100.0);

    // Qt5 na natywnym Waylandzie nie umie przezroczystosci - potrzebny restart przez XWayland.
    if (m_settings.opacity != old.opacity && m_settings.opacity < 100
        && QGuiApplication::platformName() == QLatin1String("wayland")) {
        if (QMessageBox::question(this, tr("Ustawienia"),
                                  tr("Przezroczystość zadziała po ponownym uruchomieniu programu.\n"
                                     "Uruchomić ponownie teraz?")) == QMessageBox::Yes) {
            g_restartRequested = true;
            close();
        }
    }
}

// ---------------------------------------------------------------------------
// Schowek
// ---------------------------------------------------------------------------

void MainWindow::setClipboard(bool cut)
{
    const QStringList src = sources();
    if (src.isEmpty())
        return;

    QList<QUrl> urls;
    QByteArray gnome = cut ? "cut" : "copy";
    for (const QString &p : src) {
        if (Vfs::isDocker(p))
            continue; // inne programy i tak nie umieja sciezek docker://
        const QUrl u = QUrl::fromLocalFile(p);
        urls << u;
        gnome += '\n' + u.toEncoded();
    }
    auto *md = new QMimeData;
    if (!urls.isEmpty())
        md->setUrls(urls);
    md->setData(QLatin1String(kPathsMime), src.join('\n').toUtf8());
    md->setText(src.join('\n'));
    md->setData(QStringLiteral("x-special/gnome-copied-files"), gnome);
    md->setData(QStringLiteral("application/x-kde-cutselection"), cut ? "1" : "0");
    QApplication::clipboard()->setMimeData(md);

    statusBar()->showMessage(cut ? tr("Wycięto %1 elementów").arg(src.size())
                                 : tr("Skopiowano %1 elementów do schowka").arg(src.size()), 3000);
}

void MainWindow::clipboardPaste()
{
    const QMimeData *md = QApplication::clipboard()->mimeData();
    if (!md || (!md->hasUrls() && !md->hasFormat(QLatin1String(kPathsMime))))
        return;

    bool cut = false;
    if (md->hasFormat(QStringLiteral("application/x-kde-cutselection")))
        cut = md->data(QStringLiteral("application/x-kde-cutselection")).startsWith('1');
    else if (md->hasFormat(QStringLiteral("x-special/gnome-copied-files")))
        cut = md->data(QStringLiteral("x-special/gnome-copied-files")).startsWith("cut");

    QStringList src;
    if (md->hasFormat(QLatin1String(kPathsMime))) {
        src = QString::fromUtf8(md->data(QLatin1String(kPathsMime))).split('\n', Qt::SkipEmptyParts);
    } else {
        for (const QUrl &u : md->urls())
            if (u.isLocalFile())
                src << u.toLocalFile();
    }
    if (src.isEmpty())
        return;

    doTransfer(src, active()->currentPath(), cut, cut ? tr("Przenieś") : tr("Wklej"));
    if (cut)
        QApplication::clipboard()->clear();
}

void MainWindow::copyPathToClipboard()
{
    QStringList src = sources();
    if (src.isEmpty())
        src << active()->currentPath();
    for (QString &p : src)
        p = Remote::scpPath(p); // na maszynie zdalnej: user@host:/sciezka
    QApplication::clipboard()->setText(src.join('\n'));
    statusBar()->showMessage(tr("Skopiowano ścieżkę"), 2000);
}

// ---------------------------------------------------------------------------
// Inne
// ---------------------------------------------------------------------------

void MainWindow::showSearch()
{
    // Jedno okno wyszukiwania na okno programu; ponowne Ctrl+F je podnosi
    if (m_search) {
        m_search->setStartDir(active()->currentPath());
        m_search->show();
        m_search->raise();
        m_search->activateWindow();
        return;
    }
    m_search = new SearchDialog(active()->currentPath(), m_settings.showHidden, this);
    connect(m_search, &SearchDialog::goToRequested, this, [this](const QString &path) {
        FilePanel *p = active();
        if (!p->setPath(Vfs::parentOf(path), Vfs::fileName(path)))
            return;
        setActivePanel(p);
        p->focusView();
        activateWindow();
    });
    m_search->show();
}

void MainWindow::openEmbeddedTerminal()
{
    active()->openTerminal();
}

void MainWindow::toggleTerminal()
{
    active()->toggleTerminal();
}

void MainWindow::switchTerminalFocus()
{
    // Ctrl+Tab: lista <-> terminal aktywnego panelu
    for (FilePanel *p : {m_left, m_right}) {
        if (p->terminalHasFocus()) {
            p->focusView();
            return;
        }
    }
    active()->focusTerminal();
}

void MainWindow::openTerminal()
{
    if (Vfs::isDocker(active()->currentPath())) {
        if (!Docker::openTerminal(active()->currentPath()))
            QMessageBox::warning(this, tr("Terminal"), tr("Nie udało się otworzyć terminala w kontenerze."));
        return;
    }
    const QString key = Remote::keyOf(active()->currentPath());
    if (!key.isEmpty()) { // powloka na maszynie zdalnej w katalogu panelu
        const QStringList cmd = QStringList{QStringLiteral("ssh")} + Remote::sshArgs(key, true)
            + QStringList{QStringLiteral("cd -- %1 2>/dev/null; exec \"${SHELL:-/bin/sh}\" -l")
                              .arg(Remote::shellQuote(Remote::remotePath(active()->currentPath())))};
        const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper();
        const bool konsole = desktop.contains(QLatin1String("KDE"))
                             && !QStandardPaths::findExecutable(QStringLiteral("konsole")).isEmpty();
        if (!QProcess::startDetached(konsole ? QStringLiteral("konsole") : QStringLiteral("x-terminal-emulator"),
                                     QStringList{QStringLiteral("-e")} + cmd))
            QMessageBox::warning(this, tr("Terminal"), tr("Nie znaleziono emulatora terminala."));
        return;
    }
    if (!AppFinder::openTerminal(active()->currentPath()))
        QMessageBox::warning(this, tr("Terminal"), tr("Nie znaleziono emulatora terminala."));
}

static QString permString(QFile::Permissions p)
{
    QString s;
    s += p & QFile::ReadOwner ? 'r' : '-';
    s += p & QFile::WriteOwner ? 'w' : '-';
    s += p & QFile::ExeOwner ? 'x' : '-';
    s += p & QFile::ReadGroup ? 'r' : '-';
    s += p & QFile::WriteGroup ? 'w' : '-';
    s += p & QFile::ExeGroup ? 'x' : '-';
    s += p & QFile::ReadOther ? 'r' : '-';
    s += p & QFile::WriteOther ? 'w' : '-';
    s += p & QFile::ExeOther ? 'x' : '-';
    return s;
}

void MainWindow::showProperties()
{
    QStringList src = sources();
    if (src.isEmpty())
        src << active()->currentPath();

    QLocale loc;
    auto sizeText = [&loc](qint64 bytes) {
        return QStringLiteral("%1 (%2 B)").arg(loc.formattedDataSize(bytes), loc.toString(bytes));
    };

    if (Vfs::isDocker(src.first())) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        qint64 total = 0;
        for (const QString &p : src)
            total += qMax<qint64>(0, Docker::diskUsage(p));
        const bool dir = src.size() == 1 && Vfs::isDir(src.first());
        QApplication::restoreOverrideCursor();
        QString container, inner;
        Vfs::parseDocker(src.first(), &container, &inner);
        QString text;
        if (src.size() == 1) {
            const QMimeType mime = QMimeDatabase().mimeTypeForFile(Vfs::fileName(src.first()), QMimeDatabase::MatchExtension);
            text = tr("<b>%1</b><br><br>Typ: %2<br>Kontener: %3<br>Lokalizacja: %4<br>Rozmiar: %5")
                       .arg(Vfs::fileName(src.first()).toHtmlEscaped(),
                            dir ? tr("katalog") : mime.comment().toHtmlEscaped(),
                            container.toHtmlEscaped(),
                            QFileInfo(inner).path().toHtmlEscaped(),
                            sizeText(total));
        } else {
            text = tr("Zaznaczono %1 elementów<br>Kontener: %2<br>Rozmiar: %3")
                       .arg(src.size()).arg(container.toHtmlEscaped(), sizeText(total));
        }
        QMessageBox box(QMessageBox::Information, tr("Właściwości"), text, QMessageBox::Close, this);
        box.exec();
        return;
    }

    const bool remote = Remote::isRemote(src.first());
    QApplication::setOverrideCursor(Qt::WaitCursor);
    qint64 total = 0, files = 0;
    for (const QString &p : src) {
        if (remote) { // du na maszynie zdalnej zamiast przegladania przez siec
            total += qMax<qint64>(0, Remote::diskUsage(p));
            continue;
        }
        qint64 n = 0;
        total += FileOps::totalSize(p, &n);
        files += n;
    }
    QApplication::restoreOverrideCursor();

    QDialog dlg(this);
    dlg.setWindowTitle(tr("Właściwości"));
    auto *form = new QFormLayout;
    auto addRow = [&](const QString &label, const QString &value) {
        auto *l = new QLabel(value, &dlg);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setWordWrap(true);
        form->addRow(label, l);
    };

    if (src.size() == 1) {
        const QFileInfo fi(src.first());
        const QMimeType mime = QMimeDatabase().mimeTypeForFile(fi);
        auto *iconLabel = new QLabel(&dlg);
        iconLabel->setPixmap(QIcon::fromTheme(mime.iconName(), QIcon::fromTheme(mime.genericIconName())).pixmap(48, 48));
        form->addRow(iconLabel, new QLabel(QStringLiteral("<b>%1</b>").arg(fi.fileName().toHtmlEscaped()), &dlg));
        addRow(tr("Typ:"), QStringLiteral("%1 (%2)").arg(mime.comment(), mime.name()));
        addRow(tr("Lokalizacja:"), Remote::displayPath(fi.absolutePath()));
        if (fi.isSymLink())
            addRow(tr("Dowiązanie do:"), fi.symLinkTarget());
        addRow(tr("Rozmiar:"), sizeText(total));
        if (fi.isDir() && !remote)
            addRow(tr("Zawiera:"), tr("%1 plików").arg(loc.toString(files)));
        if (fi.birthTime().isValid())
            addRow(tr("Utworzono:"), loc.toString(fi.birthTime(), QLocale::LongFormat));
        addRow(tr("Zmodyfikowano:"), loc.toString(fi.lastModified(), QLocale::LongFormat));
        addRow(tr("Właściciel:"), QStringLiteral("%1 : %2").arg(fi.owner(), fi.group()));
        addRow(tr("Uprawnienia:"), permString(fi.permissions()));
    } else {
        addRow(tr("Zaznaczono:"), tr("%1 elementów").arg(src.size()));
        addRow(tr("Lokalizacja:"), Remote::displayPath(active()->currentPath()));
        addRow(tr("Rozmiar:"), sizeText(total));
        if (!remote)
            addRow(tr("Plików razem:"), loc.toString(files));
    }

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto *lay = new QVBoxLayout(&dlg);
    lay->addLayout(form);
    lay->addWidget(buttons);
    dlg.resize(420, dlg.sizeHint().height());
    dlg.exec();
}

void MainWindow::unmountDrive(const Drive &drive, bool powerOff)
{
    // Panele, ktore sa na tym dysku, przenies do katalogu domowego.
    const QString mp = QDir::cleanPath(drive.mountPoint);
    for (FilePanel *p : {m_left, m_right}) {
        const QString path = p->currentPath();
        if (!mp.isEmpty() && (path == mp || path.startsWith(mp + '/')))
            p->setPath(drive.machine.isEmpty() ? QDir::homePath() : Remote::homeOf(drive.machine));
    }

    QApplication::setOverrideCursor(Qt::BusyCursor);
    DriveManager::instance()->unmount(drive, powerOff, [this, drive, powerOff](const QString &, const QString &err) {
        QApplication::restoreOverrideCursor();
        if (!err.isEmpty()) {
            QMessageBox::warning(this, tr("Odmontowanie"),
                                 tr("Nie udało się odmontować %1:\n%2").arg(drive.displayName(), err));
            return;
        }
        statusBar()->showMessage(powerOff ? tr("%1 - można bezpiecznie odłączyć").arg(drive.displayName())
                                          : tr("%1 odmontowany").arg(drive.displayName()), 5000);
    });
}

void MainWindow::addMedium(FilePanel *panel)
{
    MediumDialog dlg(this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    SshSite::addOrUpdate(dlg.site());
    if (dlg.connectNow())
        connectSite(panel, dlg.site());
    else
        statusBar()->showMessage(tr("Zapisano połączenie %1").arg(dlg.site().title()), 3000);
}

void MainWindow::manageConnections(FilePanel *panel)
{
    ConnectionsDialog dlg(this);
    if (dlg.exec() == QDialog::Accepted && !dlg.site().host.isEmpty())
        connectSite(panel, dlg.site());
}

void MainWindow::connectSite(FilePanel *panel, const SshSite &site)
{
    statusBar()->showMessage(tr("Łączenie z %1...").arg(site.title()));
    QPointer<FilePanel> target(panel);
    Remote::connect(site, this, [this, target, site](const QString &key, const QString &err) {
        statusBar()->clearMessage();
        if (!err.isEmpty()) {
            QMessageBox::warning(this, tr("Maszyna zdalna"), tr("Nie udało się połączyć z %1:\n\n%2").arg(site.title(), err));
            return;
        }
        if (key.isEmpty())
            return; // anulowano
        // Uzytkownik wpisany w oknie hasla - zapamietaj go w zapisanej maszynie,
        // inaczej lista pokazywalaby ja jako niepolaczona i kolejne klikniecie pytaloby o haslo
        Remote::Machine m;
        if (Remote::machine(key, &m) && m.site.user != site.user) {
            for (const SshSite &saved : SshSite::loadSaved()) {
                if (saved.sameServer(site) && saved.user == site.user && saved.name == site.name) {
                    SshSite updated = saved;
                    updated.user = m.site.user;
                    SshSite::addOrUpdate(updated, &saved);
                    break;
                }
            }
        }
        DriveManager::instance()->refresh();
        if (target) {
            // Panel "przechodzi" na maszyne: katalog startowy albo domowy na niej
            QString start = site.remotePath.trimmed();
            if (start.startsWith('~'))
                start = Remote::remotePath(Remote::homeOf(key)) + start.mid(1);
            const QString path = start.isEmpty() ? Remote::homeOf(key) : Remote::localPath(key, start);
            if (!target->setPath(path))
                target->setPath(Remote::homeOf(key));
            setActivePanel(target);
            target->focusView();
        }
        statusBar()->showMessage(tr("Połączono z %1").arg(site.title()), 4000);
    });
}

void MainWindow::disconnectMachine(const QString &key)
{
    Remote::Machine m;
    const QString title = Remote::machine(key, &m) ? m.title() : key;
    // Panele na tej maszynie (takze w jej kontenerach) wracaja na ten komputer
    for (FilePanel *p : {m_left, m_right}) {
        if (Remote::keyOf(p->currentPath()) == key) {
            p->hideTerminal();
            p->setPath(QDir::homePath());
        }
    }
    QApplication::setOverrideCursor(Qt::BusyCursor);
    Remote::disconnect(key);
    QApplication::restoreOverrideCursor();
    DriveManager::instance()->forget(key);
    statusBar()->showMessage(tr("Rozłączono z %1").arg(title), 4000);
}

void MainWindow::connectionLost(const QString &key)
{
    // Jedno pytanie na raz, nawet gdy oba panele zauwaza zerwanie
    if (m_lostPrompt.contains(key))
        return;
    Remote::Machine m;
    if (!Remote::machine(key, &m)) {
        for (FilePanel *p : {m_left, m_right})
            if (Remote::keyOf(p->currentPath()) == key)
                p->setPath(QDir::homePath());
        return;
    }
    m_lostPrompt.insert(key);
    const auto r = QMessageBox::question(this, tr("Maszyna zdalna"),
        tr("Połączenie z %1 zostało zerwane (np. sesja wygasła albo sieć przestała działać).\n\n"
           "Połączyć ponownie?").arg(m.title()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    auto giveUp = [this, key]() {
        m_lostPrompt.remove(key);
        disconnectMachine(key); // sprzatanie: bez kolejnych pytan o haslo
    };
    if (r != QMessageBox::Yes) {
        giveUp();
        return;
    }
    const SshSite site = m.site;
    Remote::connect(site, this, [this, key, site, giveUp](const QString &k, const QString &err) {
        if (k.isEmpty()) { // anulowane albo blad - koniec, bez ponownego pytania
            if (!err.isEmpty())
                QMessageBox::warning(this, tr("Maszyna zdalna"),
                                     tr("Nie udało się połączyć z %1:\n\n%2").arg(site.title(), err));
            giveUp();
            return;
        }
        m_lostPrompt.remove(key);
        DriveManager::instance()->refresh();
        for (FilePanel *p : {m_left, m_right})
            if (Remote::keyOf(p->currentPath()) == key)
                p->refresh();
        statusBar()->showMessage(tr("Połączono ponownie z %1").arg(site.title()), 4000);
    });
}

void MainWindow::handleDrop(FilePanel *panel, const QStringList &files, const QString &targetDir,
                            Qt::DropAction, const QPoint &globalPos)
{
    const QString target = Vfs::clean(targetDir);

    bool move = false;
    const Qt::KeyboardModifiers mods = QApplication::queryKeyboardModifiers();
    if (mods & Qt::ShiftModifier) {
        move = true;
    } else if (mods & Qt::ControlModifier) {
        move = false;
    } else {
        // Bez klawiszy - zapytaj, jak w Dolphinie
        QMenu menu(this);
        const QString where = Vfs::fileName(target).isEmpty() ? target : Vfs::fileName(target);
        menu.addSection(files.size() == 1 ? Vfs::fileName(files.first())
                                          : tr("%1 elementów").arg(files.size()));
        QAction *copy = menu.addAction(QIcon::fromTheme(QStringLiteral("edit-copy")),
                                       tr("Kopiuj do \"%1\"").arg(where) + QStringLiteral("\tCtrl"));
        QAction *mv = menu.addAction(QIcon::fromTheme(QStringLiteral("go-jump")),
                                     tr("Przenieś do \"%1\"").arg(where) + QStringLiteral("\tShift"));
        menu.addSeparator();
        menu.addAction(QIcon::fromTheme(QStringLiteral("process-stop")), tr("Anuluj") + QStringLiteral("\tEsc"));
        menu.setActiveAction(copy);
        QAction *chosen = menu.exec(globalPos.isNull() ? QCursor::pos() : globalPos);
        if (chosen == copy)
            move = false;
        else if (chosen == mv)
            move = true;
        else
            return;
    }

    setActivePanel(panel);
    doTransfer(files, target, move, move ? tr("Przenieś") : tr("Kopiuj"));
    m_left->clearSelection();
    m_right->clearSelection();
}

void MainWindow::openLocation(const QString &path)
{
    const QFileInfo fi(path);
    if (fi.isDir())
        active()->setPath(fi.absoluteFilePath());
    else if (fi.exists())
        active()->setPath(fi.absolutePath(), fi.fileName());
    else
        return;
    active()->focusView();
}

void MainWindow::showLocationProperties(const QString &path)
{
    openLocation(path);
    QTimer::singleShot(0, this, &MainWindow::showProperties);
}
