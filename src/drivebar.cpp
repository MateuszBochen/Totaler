#include "drivebar.h"
#include "docker.h"
#include "vfs/vfs.h"
#include "remote.h"

#include <QDir>
#include <QHBoxLayout>
#include <QMenu>
#include <QMessageBox>
#include <QToolButton>

static QString elide(const QString &s, int max = 14)
{
    return s.size() <= max ? s : s.left(max - 1) + QChar(0x2026);
}

DriveBar::DriveBar(QWidget *parent)
    : QWidget(parent)
{
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(1);

    m_more = new QToolButton(this);
    m_more->setText(tr("Dyski"));
    m_more->setIcon(QIcon::fromTheme(QStringLiteral("drive-multidisk"), QIcon::fromTheme(QStringLiteral("drive-harddisk"))));
    m_more->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_more->setPopupMode(QToolButton::InstantPopup);
    m_more->setAutoRaise(true);
    m_more->setFocusPolicy(Qt::NoFocus);
    m_more->setToolTip(tr("Dyski, kontenery i maszyny zdalne (Alt+F1 / Alt+F2)"));
    auto *menu = new QMenu(m_more);
    connect(menu, &QMenu::aboutToShow, this, [this, menu]() { fillMenu(menu); });
    // Prawy przycisk na zapisanej maszynie zdalnej: Usun
    menu->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(menu, &QWidget::customContextMenuRequested, this, [this, menu](const QPoint &pos) {
        QAction *a = menu->actionAt(pos);
        if (!a || !a->property("siteIndex").isValid())
            return;
        const int idx = a->property("siteIndex").toInt();
        const QList<SshSite> sites = SshSite::loadSaved();
        if (idx < 0 || idx >= sites.size())
            return;
        const SshSite site = sites[idx];
        QMenu ctx;
        QAction *del = ctx.addAction(QIcon::fromTheme(QStringLiteral("edit-delete")), tr("Usuń"));
        if (ctx.exec(menu->mapToGlobal(pos)) != del)
            return;
        menu->close();
        if (QMessageBox::question(this, tr("Usuń"), tr("Usunąć maszynę \"%1\" z listy?").arg(site.title()))
            != QMessageBox::Yes)
            return;
        QList<SshSite> all = SshSite::loadSaved();
        for (int i = 0; i < all.size(); ++i) {
            if (all[i].sameServer(site) && all[i].name == site.name) {
                all.removeAt(i);
                break;
            }
        }
        SshSite::saveAll(all);
    });
    m_more->setMenu(menu);

    auto *add = new QToolButton(this);
    add->setIcon(QIcon::fromTheme(QStringLiteral("list-add")));
    add->setAutoRaise(true);
    add->setFocusPolicy(Qt::NoFocus);
    add->setToolTip(tr("Połącz z maszyną zdalną (SSH)"));
    connect(add, &QToolButton::clicked, this, &DriveBar::addMediumRequested);

    // Pokazywany, gdy panel jest na maszynie zdalnej: jej nazwa + menu (rozlacz / wroc)
    m_machineButton = new QToolButton(this);
    m_machineButton->setIcon(QIcon::fromTheme(QStringLiteral("network-server")));
    m_machineButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_machineButton->setPopupMode(QToolButton::InstantPopup);
    m_machineButton->setAutoRaise(true);
    m_machineButton->setFocusPolicy(Qt::NoFocus);
    QFont mf = m_machineButton->font();
    mf.setBold(true);
    m_machineButton->setFont(mf);
    auto *mmenu = new QMenu(m_machineButton);
    connect(mmenu, &QMenu::aboutToShow, this, [this, mmenu]() {
        mmenu->clear();
        mmenu->addAction(QIcon::fromTheme(QStringLiteral("computer")), tr("Wróć na ten komputer"), this,
                         [this]() { emit pathRequested(QDir::homePath()); });
        const QString key = m_machine;
        mmenu->addAction(QIcon::fromTheme(QStringLiteral("network-disconnect")), tr("Rozłącz"), this,
                         [this, key]() { emit disconnectRequested(key); });
    });
    m_machineButton->setMenu(mmenu);
    m_machineButton->hide();
    m_layout->addWidget(m_machineButton);

    m_layout->addStretch(1);
    m_layout->addWidget(add);
    m_layout->addWidget(m_more);

    connect(DriveManager::instance(), &DriveManager::changed, this, &DriveBar::rebuild);
    rebuild();
}

void DriveBar::rebuild()
{
    qDeleteAll(m_buttons);
    m_buttons.clear();
    m_shown.clear();

    Remote::Machine m;
    const bool remote = Remote::machine(m_machine, &m);
    m_machineButton->setVisible(remote);
    if (remote) {
        m_machineButton->setText(elide(m.title(), 20));
        m_machineButton->setToolTip(tr("Maszyna zdalna: %1\nPliki, dyski i kontenery pokazywane są z tej maszyny.")
                                        .arg(m.site.address()));
    }
    int pos = 1; // za przyciskiem maszyny
    for (const Drive &d : DriveManager::instance()->drives(m_machine)) {
        if (!d.showInBar())
            continue;
        auto *b = new QToolButton(this);
        b->setText(elide(d.displayName()));
        b->setIcon(d.icon());
        b->setIconSize(QSize(16, 16));
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setAutoRaise(true);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(d.description());
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        if (!d.mounted) {
            QFont f = b->font();
            f.setItalic(true);
            b->setFont(f);
        }
        connect(b, &QToolButton::clicked, this, [this, d]() {
            updateChecked(); // nie zmieniaj podswietlenia dopoki panel faktycznie nie przejdzie
            emit driveActivated(d);
        });
        connect(b, &QWidget::customContextMenuRequested, this, [this, b, d](const QPoint &p) {
            showButtonMenu(d, b->mapToGlobal(p));
        });
        m_layout->insertWidget(pos++, b);
        m_buttons << b;
        m_shown << d;
    }
    updateChecked();
}

void DriveBar::setCurrentPath(const QString &path)
{
    m_path = path;
    const QString key = Remote::keyOf(path);
    if (key != m_machine) {
        m_machine = key;
        rebuild();
        return;
    }
    updateChecked();
}

void DriveBar::updateChecked()
{
    // Najdluzszy pasujacy punkt montowania wygrywa (np. ~ zamiast /).
    int best = -1, bestLen = -1;
    for (int i = 0; i < m_shown.size(); ++i) {
        const Drive &d = m_shown[i];
        if (!d.mounted)
            continue;
        const QString mp = QDir::cleanPath(d.mountPoint);
        const bool inside = m_path == mp || m_path.startsWith(mp.endsWith('/') ? mp : mp + '/');
        if (inside && mp.size() > bestLen) {
            best = i;
            bestLen = mp.size();
        }
    }
    for (int i = 0; i < m_buttons.size(); ++i)
        m_buttons[i]->setChecked(i == best);
}

void DriveBar::fillMenu(QMenu *menu)
{
    menu->clear();
    Remote::Machine machine;
    if (Remote::machine(m_machine, &machine))
        menu->addSection(tr("Maszyna zdalna: %1").arg(machine.title()));
    bool separatorDone = false;
    for (const Drive &d : DriveManager::instance()->drives(m_machine)) {
        if (!d.mounted && !separatorDone) {
            menu->addSection(tr("Niezamontowane"));
            separatorDone = true;
        }
        QString text = d.displayName();
        if (d.kind != Drive::Root && d.kind != Drive::Home && !d.device.isEmpty())
            text += QStringLiteral("   (%1)").arg(d.device);
        QAction *a = menu->addAction(d.icon(), text);
        a->setToolTip(d.description());
        connect(a, &QAction::triggered, this, [this, d]() { emit driveActivated(d); });
    }
    // --- Uruchomione kontenery Docker ---
    const QList<Docker::Container> containers = DriveManager::instance()->containers(m_machine);
    if (!containers.isEmpty()) {
        menu->addSection(tr("Docker"));
        const QIcon dockerIcon = QIcon::fromTheme(QStringLiteral("docker"),
                                 QIcon::fromTheme(QStringLiteral("application-x-executable"),
                                 QIcon::fromTheme(QStringLiteral("package-x-generic"))));
        for (const Docker::Container &c : containers) {
            QAction *a = menu->addAction(dockerIcon, QStringLiteral("%1   (%2)").arg(c.name, c.image));
            a->setToolTip(tr("%1\n%2\nID: %3").arg(c.image, c.status, c.id));
            const QString path = Vfs::dockerPath(m_machine.isEmpty() ? c.name : m_machine + ':' + c.name,
                                                 QStringLiteral("/"));
            connect(a, &QAction::triggered, this, [this, path]() { emit pathRequested(path); });
        }
    }

    // --- Maszyny: ten komputer, zapisane maszyny zdalne + hosty z ~/.ssh/config ---
    const QList<SshSite> sites = SshSite::loadSaved();
    const QStringList cfgHosts = SshSite::sshConfigHosts();
    menu->addSection(tr("Maszyny"));
    if (!m_machine.isEmpty()) {
        QAction *a = menu->addAction(QIcon::fromTheme(QStringLiteral("computer")), tr("Ten komputer"));
        connect(a, &QAction::triggered, this, [this]() { emit pathRequested(QDir::homePath()); });
    }
    for (int si = 0; si < sites.size(); ++si) {
        const SshSite &s = sites[si];
        const bool on = Remote::isConnected(s);
        QString text = s.title();
        if (!s.name.isEmpty())
            text += QStringLiteral("   (%1)").arg(s.address());
        QAction *a = menu->addAction(QIcon::fromTheme(on ? QStringLiteral("network-connect") : QStringLiteral("network-server")),
                                     on ? text + QStringLiteral("   \u2713") : text);
        a->setToolTip(on ? tr("Połączona - kliknij, aby otworzyć w tym panelu (prawy przycisk: usuń)")
                         : tr("Kliknij, aby połączyć (prawy przycisk: usuń)"));
        a->setProperty("siteIndex", si);
        connect(a, &QAction::triggered, this, [this, s]() { emit connectRequested(s); });
    }
    for (const QString &h : cfgHosts) {
        bool already = false;
        for (const SshSite &s : sites)
            already = already || (s.host == h && s.user.isEmpty() && s.port == 22);
        if (already)
            continue;
        SshSite s;
        s.host = h;
        QAction *a = menu->addAction(QIcon::fromTheme(QStringLiteral("network-server")),
                                     tr("%1   (ssh config)").arg(h));
        connect(a, &QAction::triggered, this, [this, s]() { emit connectRequested(s); });
    }
    QAction *add = menu->addAction(QIcon::fromTheme(QStringLiteral("list-add")), tr("Dodaj maszynę zdalną..."));
    QFont bold = add->font();
    bold.setBold(true);
    add->setFont(bold);
    connect(add, &QAction::triggered, this, &DriveBar::addMediumRequested);
    if (!sites.isEmpty())
        menu->addAction(QIcon::fromTheme(QStringLiteral("configure")), tr("Zarządzaj maszynami..."),
                        this, &DriveBar::manageConnectionsRequested);
    menu->addSeparator();
    QAction *r = menu->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), tr("Odśwież listę"));
    connect(r, &QAction::triggered, DriveManager::instance(), &DriveManager::refresh);
}

void DriveBar::showButtonMenu(const Drive &d, const QPoint &globalPos)
{
    QMenu menu;
    menu.addAction(QIcon::fromTheme(QStringLiteral("document-open")),
                   d.mounted ? tr("Otwórz") : tr("Zamontuj i otwórz"),
                   this, [this, d]() { emit driveActivated(d); });
    if (d.canUnmount()) {
        menu.addSeparator();
        menu.addAction(QIcon::fromTheme(QStringLiteral("media-eject")),
                       d.kind == Drive::Network ? tr("Rozłącz") : tr("Odmontuj"),
                       this, [this, d]() { emit unmountRequested(d, false); });
    }
    if (d.kind == Drive::Removable && !d.device.isEmpty()) {
        menu.addAction(QIcon::fromTheme(QStringLiteral("media-eject")), tr("Bezpiecznie wysuń"),
                       this, [this, d]() { emit unmountRequested(d, true); });
    }
    menu.exec(globalPos);
}

void DriveBar::showDriveMenu()
{
    m_more->showMenu();
}
