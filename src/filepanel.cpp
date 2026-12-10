#include "filepanel.h"
#include "dirmodel.h"
#include "docker.h"
#include "drivebar.h"
#include "fileops.h"
#include "panelview.h"
#include "remote.h"
#include "terminalwidget.h"

#include <QApplication>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QDesktopServices>
#include <QDirIterator>
#include <QDir>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QSet>
#include <QSettings>
#include <QSplitter>
#include <QStorageInfo>
#include <QUrl>
#include <QVBoxLayout>

FilePanel::FilePanel(QWidget *parent)
    : QWidget(parent)
{
    m_model = new DirModel(this);

    m_driveBar = new DriveBar(this);
    m_pathEdit = new QLineEdit(this);

    m_view = new PanelView(this);
    m_view->setModel(m_model);
    m_view->sortByColumn(DirModel::Name, Qt::AscendingOrder);
    // Wszystkie kolumny do przeciagania myszka; Nazwa wypelnia reszte szerokosci.
    // Podwojne klikniecie na granicy = dopasuj do zawartosci (QTreeView robi to sam).
    QHeaderView *h = m_view->header();
    h->setStretchLastSection(false);
    h->setSectionResizeMode(QHeaderView::Interactive);
    h->setMinimumSectionSize(40);
    const QFontMetrics fm(m_view->font());
    h->resizeSection(DirModel::Ext, fm.horizontalAdvance(QStringLiteral("Rozsz.")) + 34);
    h->resizeSection(DirModel::Size, fm.horizontalAdvance(QStringLiteral("9 999 999 999")) + 24);
    h->resizeSection(DirModel::Date, fm.horizontalAdvance(QStringLiteral("2026-12-31 23:59")) + 24);
    connect(h, &QHeaderView::sectionResized, this, [this, h](int logical, int oldSize, int newSize) {
        if (m_fitting)
            return;
        if (logical == DirModel::Name) {
            // Przeciagniecie prawej krawedzi Nazwy: sasiednia kolumna (Rozsz.) oddaje/zabiera miejsce
            m_fitting = true;
            h->resizeSection(DirModel::Ext, qMax(h->minimumSectionSize(), h->sectionSize(DirModel::Ext) - (newSize - oldSize)));
            m_fitting = false;
        }
        fitNameColumn();
    });

    m_status = new QLabel(this);

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(2, 2, 2, 2);
    lay->setSpacing(2);
    lay->addWidget(m_driveBar);
    lay->addWidget(m_pathEdit);
    m_split = new QSplitter(Qt::Vertical, this);
    m_split->setChildrenCollapsible(false);
    m_split->addWidget(m_view);
    lay->addWidget(m_split, 1);
    lay->addWidget(m_status);

    m_view->installEventFilter(this);
    m_view->viewport()->installEventFilter(this);
    m_pathEdit->installEventFilter(this);

    connect(m_driveBar, &DriveBar::driveActivated, this, &FilePanel::openDrive);
    connect(m_driveBar, &DriveBar::unmountRequested, this, &FilePanel::unmountRequested);
    connect(m_driveBar, &DriveBar::connectRequested, this, [this](const SshSite &s) { emit connectRequested(this, s); });
    connect(m_driveBar, &DriveBar::addMediumRequested, this, [this]() { emit addMediumRequested(this); });
    connect(m_driveBar, &DriveBar::manageConnectionsRequested, this, [this]() { emit manageConnectionsRequested(this); });
    connect(m_driveBar, &DriveBar::disconnectRequested, this, [this](const QString &key) { emit disconnectRequested(this, key); });
    connect(m_driveBar, &DriveBar::pathRequested, this, [this](const QString &path) {
        if (setPath(path))
            focusView();
    });
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_view, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const QModelIndex idx = m_view->indexAt(pos);
        const bool onItem = idx.isValid() && !m_model->isParentEntry(idx.row());
        if (!onItem)
            m_view->clearSelection();
        emit activated(this);
        emit contextMenuRequested(this, m_view->viewport()->mapToGlobal(pos), onItem);
    });
    connect(m_view, &QTreeView::doubleClicked, this, [this](const QModelIndex &i) { openRow(i.row()); });
    connect(m_pathEdit, &QLineEdit::returnPressed, this, [this]() {
        // "serwer:/x", "/x" i "~/x" na maszynie panelu, docker://...
        const QString text = Remote::fromInput(QDir::fromNativeSeparators(m_pathEdit->text().trimmed()), currentPath());
        QString target;
        if (Vfs::isDocker(text) || text.startsWith('/'))
            target = text;
        else if (Vfs::isDocker(currentPath()))
            target = Vfs::join(currentPath(), text);
        else
            target = QDir(currentPath()).absoluteFilePath(text);
        if (setPath(target))
            focusView();
        else
            m_pathEdit->setText(Remote::displayPath(currentPath()));
    });
    connect(m_model, &DirModel::directoryChanged, this, &FilePanel::refresh);
    connect(m_model, &DirModel::filesDropped, this,
            [this](const QStringList &files, const QString &target, Qt::DropAction action) {
        emit filesDropped(this, files, target, action, m_view->lastDropPos());
    });
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, &FilePanel::updateStatus);

    setActive(false);
}

QString FilePanel::currentPath() const
{
    return m_model->path();
}

bool FilePanel::setPath(const QString &path, const QString &select)
{
    // Przerwij liczenie rozmiarow z poprzedniego katalogu
    if (m_sizeCancel && Vfs::clean(path) != currentPath()) {
        *m_sizeCancel = true;
        m_sizeCancel.reset();
        m_sizeJobs = 0;
    }
    QString error;
    const QString key = Remote::keyOf(path);
    if (!key.isEmpty() && !Remote::alive(key)) {
        emit connectionLost(this, key);
        return false;
    }
    if (!m_model->setPath(path, &error)) {
        if (Vfs::isDocker(path) && !error.isEmpty())
            QMessageBox::warning(this, tr("Docker"), tr("Nie można otworzyć %1\n\n%2").arg(Remote::displayPath(path), error));
        return false;
    }
    m_pathEdit->setText(Remote::displayPath(m_model->path()));
    m_driveBar->setCurrentPath(m_model->path());
    m_pathEdit->setToolTip(Remote::keyOf(m_model->path()).isEmpty()
        ? QString()
        : tr("Ścieżki zaczynające się od / i ~ są na maszynie zdalnej.\n"
             "Na tym komputerze: local:/ścieżka (albo file:///ścieżka)."));
    const int row = select.isEmpty() ? 0 : m_model->rowOf(select);
    setCursor(row < 0 ? 0 : row);
    updateStatus();
    return true;
}

void FilePanel::refresh()
{
    m_wherePath.clear(); // po zmianach (kopiowanie, usuwanie) przelicz wolne miejsce
    // Zachowaj kursor i zaznaczenie po nazwach, przeladuj, odtworz.
    const int oldRow = m_view->currentIndex().row();
    const QString curName = m_model->fileName(oldRow);
    QSet<QString> selected;
    for (const QModelIndex &i : m_view->selectionModel()->selectedRows(0))
        selected.insert(m_model->fileName(i.row()));

    QString p = currentPath();
    const QString key = Remote::keyOf(p);
    if (!key.isEmpty() && !Remote::alive(key)) {
        emit connectionLost(this, key); // jeden komunikat w oknie glownym, bez pytan o haslo w tle
        return;
    }
    if (Vfs::isDocker(p)) {
        QString error;
        if (!m_model->reload(&error)) { // kontener zatrzymany albo katalog zniknal
            QMessageBox::warning(this, tr("Docker"), tr("Nie można odświeżyć %1\n\n%2").arg(p, error));
            setPath(QDir::homePath());
            return;
        }
    } else {
        // Katalog zniknal? Idz w gore az do istniejacego.
        if (!QFileInfo(p).isDir()) {
            while (!QFileInfo(p).isDir() && !QDir(p).isRoot() && !Remote::isMountRoot(p))
                p = QFileInfo(p).absolutePath();
            setPath(p);
            return;
        }
        m_model->reload();
    }

    QItemSelection sel;
    for (const QString &name : selected) {
        const int r = m_model->rowOf(name);
        if (r >= 0)
            sel.select(m_model->index(r, 0), m_model->index(r, DirModel::ColumnCount - 1));
    }
    m_view->selectionModel()->select(sel, QItemSelectionModel::Select);

    int row = m_model->rowOf(curName);
    if (row < 0)
        row = qMin(oldRow, m_model->rowCount() - 1);
    setCursor(row);
    updateStatus();
}

void FilePanel::selectName(const QString &name)
{
    refresh();
    const int row = m_model->rowOf(name);
    if (row >= 0)
        setCursor(row);
}

void FilePanel::setCursor(int row)
{
    if (row >= 0 && row < m_model->rowCount())
        m_view->setCursorRow(m_model->index(row, 0));
}

QStringList FilePanel::selectedPaths() const
{
    QList<int> rows;
    for (const QModelIndex &i : m_view->selectionModel()->selectedRows(0))
        if (!m_model->isParentEntry(i.row()))
            rows << i.row();
    std::sort(rows.begin(), rows.end());
    QStringList out;
    for (int r : rows)
        out << m_model->filePath(r);
    return out;
}

QString FilePanel::currentFilePath() const
{
    const int row = m_view->currentIndex().row();
    if (row < 0 || m_model->isParentEntry(row))
        return QString();
    return m_model->filePath(row);
}

void FilePanel::clearSelection()
{
    m_view->clearSelection();
}

void FilePanel::setActive(bool active)
{
    m_pathEdit->setStyleSheet(active
        ? QStringLiteral("QLineEdit { background: palette(highlight); color: palette(highlighted-text); font-weight: bold; }")
        : QString());
}

void FilePanel::focusView()
{
    m_view->setFocus(Qt::OtherFocusReason);
}

void FilePanel::goUp()
{
    const QString parent = Vfs::parentOf(currentPath());
    if (parent.isEmpty())
        return;
    setPath(parent, Vfs::fileName(currentPath()));
}

void FilePanel::goHome()
{
    // ~ maszyny, na ktorej jest panel
    const QString key = Remote::keyOf(currentPath());
    setPath(key.isEmpty() ? QDir::homePath() : Remote::homeOf(key));
    focusView();
}

void FilePanel::setShowHidden(bool show)
{
    m_model->setShowHidden(show);
    if (!currentPath().isEmpty())
        refresh();
}

void FilePanel::openRow(int row)
{
    if (row < 0)
        return;
    if (m_model->isParentEntry(row))
        goUp();
    else if (m_model->isDir(row))
        setPath(m_model->filePath(row));
    else {
        QString error;
        if (!Vfs::openFile(m_model->filePath(row), &error) && !error.isEmpty())
            QMessageBox::warning(this, tr("Otwórz"), error);
    }
}

void FilePanel::calculateDirSize(int row)
{
    const QString name = m_model->fileName(row);
    const QString path = m_model->filePath(row);
    const QString dirAtStart = currentPath();
    if (m_model->isSizePending(name))
        return; // juz liczy
    if (!m_sizeCancel)
        m_sizeCancel = std::make_shared<std::atomic_bool>(false);
    auto cancel = m_sizeCancel;

    m_model->setSizePending(name, true);
    ++m_sizeJobs;
    updateStatus();

    // Liczenie w osobnym watku - okno nie zamarza przy duzych katalogach.
    auto *watcher = new QFutureWatcher<qint64>(this);
    connect(watcher, &QFutureWatcher<qint64>::finished, this, [this, watcher, name, dirAtStart, cancel]() {
        const qint64 total = watcher->result();
        watcher->deleteLater();
        --m_sizeJobs;
        if (*cancel || currentPath() != dirAtStart)
            return; // panel jest juz gdzie indziej
        m_model->setDirSizeByName(name, total);
        updateStatus();
    });
    watcher->setFuture(QtConcurrent::run([path, cancel]() -> qint64 {
        if (Vfs::isDocker(path))
            return Docker::diskUsage(path);
        if (Remote::isRemote(path))
            return Remote::diskUsage(path); // du na maszynie - bez przegladania przez siec
        return FileOps::totalSize(path, nullptr, cancel.get());
    }));
}

void FilePanel::showDriveMenu()
{
    m_driveBar->showDriveMenu();
}

void FilePanel::openDrive(const Drive &drive)
{
    if (drive.mounted) {
        setPath(drive.mountPoint);
        focusView();
        return;
    }
    QApplication::setOverrideCursor(Qt::BusyCursor);
    QPointer<FilePanel> self(this);
    DriveManager::instance()->mount(drive, [self, drive](const QString &mp, const QString &err) {
        QApplication::restoreOverrideCursor();
        if (!self)
            return;
        if (!err.isEmpty()) {
            QMessageBox::warning(self, tr("Montowanie"),
                                 tr("Nie udało się zamontować %1:\n%2").arg(drive.displayName(), err));
            return;
        }
        if (!mp.isEmpty())
            self->setPath(mp);
        self->focusView();
    });
}

void FilePanel::updateStatus()
{
    qint64 size = 0;
    int count = 0;
    for (const QModelIndex &i : m_view->selectionModel()->selectedRows(0)) {
        if (m_model->isParentEntry(i.row()))
            continue;
        ++count;
        size += m_model->fileSize(i.row());
    }
    QLocale loc;
    // Miejsce na dysku liczone raz na katalog (i przy odswiezeniu) - na maszynie zdalnej
    // kazde zapytanie to podroz przez siec, a status zmienia sie przy kazdym ruchu kursora.
    if (m_wherePath != currentPath()) {
        m_wherePath = currentPath();
        QString container;
        Remote::Machine machine;
        const bool remote = Remote::machine(Remote::keyOf(currentPath()), &machine);
        if (Vfs::parseDocker(currentPath(), &container, nullptr)) {
            const int colon = container.lastIndexOf(':');
            m_where = tr("kontener Docker: %1").arg(colon > 0 ? container.mid(colon + 1) : container);
            if (remote)
                m_where += tr(" na %1").arg(machine.title());
        } else if (remote) {
            const QStorageInfo st(currentPath()); // sshfs podaje miejsce na dysku maszyny zdalnej
            m_where = tr("%1   |   wolne: %2").arg(machine.title(), loc.formattedDataSize(st.bytesAvailable()));
        } else {
            const QStorageInfo st(currentPath());
            m_where = tr("wolne: %1").arg(loc.formattedDataSize(st.bytesAvailable()));
        }
    }
    const QString where = m_where;
    QString text = tr("Zaznaczono %1 z %2 (%3)   |   %4")
                       .arg(count)
                       .arg(m_model->fileCount())
                       .arg(size < 1024 ? QStringLiteral("%1 B").arg(size) : loc.formattedDataSize(size))
                       .arg(where);
    if (m_sizeJobs > 0)
        text += tr("   |   liczę rozmiar...");
    m_status->setText(text);
}

bool FilePanel::eventFilter(QObject *obj, QEvent *event)
{
    if (event->type() == QEvent::FocusIn
        || (obj == m_view->viewport() && event->type() == QEvent::MouseButtonPress))
        emit activated(this);
    if (obj == m_view->viewport() && event->type() == QEvent::Resize)
        fitNameColumn();

    if (obj == m_view && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        switch (ke->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
            openRow(m_view->currentIndex().row());
            return true;
        case Qt::Key_Space:
            if (ke->modifiers() == Qt::NoModifier) {
                const QModelIndex cur = m_view->currentIndex();
                if (!cur.isValid() || m_model->isParentEntry(cur.row()))
                    return true;
                if (m_model->isDir(cur.row()))
                    calculateDirSize(cur.row());
                m_view->selectionModel()->select(cur, QItemSelectionModel::Toggle | QItemSelectionModel::Rows);
                return true;
            }
            break;
        case Qt::Key_Backspace:
            goUp();
            return true;
        case Qt::Key_Tab:
        case Qt::Key_Backtab:
            emit switchRequested();
            return true;
        default:
            break;
        }
    }
    return QWidget::eventFilter(obj, event);
}

// ---------------------------------------------------------------------------
// Terminal pod lista plikow
// ---------------------------------------------------------------------------

void FilePanel::openTerminal()
{
    if (!m_terminal) {
        m_terminal = new TerminalWidget(m_split);
        m_split->addWidget(m_terminal);
        connect(m_terminal, &TerminalWidget::focusEntered, this, [this]() { emit activated(this); });
        connect(m_terminal, &TerminalWidget::finished, this, [this]() {
            hideTerminal(); // "exit" w terminalu - schowaj i wroc do listy
        });
    }
    if (!m_terminal->isVisible()) {
        m_terminal->show();
        const int total = m_split->height();
        const int h = qBound(80, QSettings().value("terminalHeight", 220).toInt(), qMax(80, total - 80));
        m_split->setSizes({total - h, h});
    }
    m_terminal->openAt(currentPath());
}

void FilePanel::toggleTerminal()
{
    if (terminalVisible())
        hideTerminal();
    else
        openTerminal();
}

void FilePanel::hideTerminal()
{
    if (!m_terminal || !m_terminal->isVisible())
        return;
    QSettings().setValue("terminalHeight", m_terminal->height());
    const bool hadFocus = m_terminal->hasTerminalFocus();
    m_terminal->hide();
    if (hadFocus || !focusWidget())
        focusView();
}

bool FilePanel::terminalVisible() const
{
    return m_terminal && m_terminal->isVisible();
}

bool FilePanel::terminalHasFocus() const
{
    return m_terminal && m_terminal->hasTerminalFocus();
}

void FilePanel::focusTerminal()
{
    if (m_terminal && m_terminal->isRunning())
        m_terminal->focusTerminal();
    else
        openTerminal();
}

// ---------------------------------------------------------------------------
// Kolumny
// ---------------------------------------------------------------------------

void FilePanel::fitNameColumn()
{
    // Nazwa dostaje cala wolna szerokosc obok pozostalych kolumn.
    QHeaderView *h = m_view->header();
    int others = 0;
    for (int c = 0; c < DirModel::ColumnCount; ++c)
        if (c != DirModel::Name && !h->isSectionHidden(c))
            others += h->sectionSize(c);
    const int w = qMax(120, m_view->viewport()->width() - others);
    if (w == h->sectionSize(DirModel::Name))
        return;
    m_fitting = true;
    h->resizeSection(DirModel::Name, w);
    m_fitting = false;
}

void FilePanel::saveColumns() const
{
    if (!objectName().isEmpty())
        QSettings().setValue(QStringLiteral("columns/") + objectName(), m_view->header()->saveState());
}

void FilePanel::restoreColumns()
{
    if (objectName().isEmpty())
        return;
    const QByteArray state = QSettings().value(QStringLiteral("columns/") + objectName()).toByteArray();
    if (!state.isEmpty()) {
        QHeaderView *h = m_view->header();
        h->restoreState(state);
        h->setSectionResizeMode(QHeaderView::Interactive); // starsze zapisy mialy tryb "Stretch"
        h->setStretchLastSection(false);
    }
    fitNameColumn();
}
