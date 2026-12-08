#include "sshconnect.h"
#include "remote.h"

#include <QApplication>
#include <QComboBox>
#include <QStackedWidget>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTextStream>
#include <QVBoxLayout>

// ---------------------------------------------------------------------------
// SshSite
// ---------------------------------------------------------------------------

QString SshSite::title() const
{
    return name.isEmpty() ? address() : name;
}

QString SshSite::address() const
{
    QString t = user.isEmpty() ? host : user + '@' + host;
    if (port != 22)
        t += ':' + QString::number(port);
    return t;
}

bool SshSite::sameServer(const SshSite &o) const
{
    return host == o.host && port == o.port && user == o.user;
}

void SshSite::addOrUpdate(const SshSite &site, const SshSite *replacing)
{
    QList<SshSite> all = loadSaved();
    const SshSite &key = replacing ? *replacing : site;
    for (SshSite &s : all) {
        if (s.sameServer(key) && (!replacing || s.name == replacing->name)) {
            s = site;
            saveAll(all);
            return;
        }
    }
    all << site;
    saveAll(all);
}

QString SshSite::mountDirName() const
{
    QString n = (user.isEmpty() ? QString() : user + '@') + host + '_' + QString::number(port);
    n.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9@._-]")), QStringLiteral("_"));
    return n;
}

QList<SshSite> SshSite::loadSaved()
{
    QSettings s(QStringLiteral("totaler"), QStringLiteral("Totaler"));
    QList<SshSite> out;
    const int n = s.beginReadArray(QStringLiteral("ssh"));
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        SshSite site;
        site.name = s.value("name").toString();
        site.host = s.value("host").toString();
        site.user = s.value("user").toString();
        site.remotePath = s.value("path").toString();
        site.port = s.value("port", 22).toInt();
        if (!site.host.isEmpty())
            out << site;
    }
    s.endArray();
    return out;
}

void SshSite::saveAll(const QList<SshSite> &sites)
{
    QSettings s(QStringLiteral("totaler"), QStringLiteral("Totaler"));
    s.beginWriteArray(QStringLiteral("ssh"), sites.size());
    for (int i = 0; i < sites.size(); ++i) {
        s.setArrayIndex(i);
        s.setValue("name", sites[i].name);
        s.setValue("host", sites[i].host);
        s.setValue("user", sites[i].user);
        s.setValue("path", sites[i].remotePath);
        s.setValue("port", sites[i].port);
    }
    s.endArray();
}

QStringList SshSite::sshConfigHosts()
{
    QStringList out;
    QFile f(QDir::homePath() + QStringLiteral("/.ssh/config"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    QTextStream in(&f);
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (!line.startsWith(QLatin1String("Host "), Qt::CaseInsensitive)
            && !line.startsWith(QLatin1String("Host\t"), Qt::CaseInsensitive))
            continue;
        for (const QString &h : line.mid(5).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts))
            if (!h.contains('*') && !h.contains('?') && !out.contains(h))
                out << h;
    }
    return out;
}

// ---------------------------------------------------------------------------
// MediumDialog - "Dodaj medium"
// ---------------------------------------------------------------------------

MediumDialog::MediumDialog(QWidget *parent, const SshSite *existing)
    : QDialog(parent)
{
    setWindowTitle(existing ? tr("Edytuj maszynę zdalną") : tr("Dodaj maszynę zdalną"));

    m_type = new QComboBox(this);
    m_type->addItem(QIcon::fromTheme(QStringLiteral("network-server")), tr("Maszyna zdalna (SSH)"));
    m_type->setEnabled(!existing);

    // --- maszyna zdalna (SSH) ---
    auto *sshPage = new QWidget(this);
    m_name = new QLineEdit(sshPage);
    m_name->setPlaceholderText(tr("(opcjonalnie) np. Serwer produkcyjny"));
    m_host = new QLineEdit(sshPage);
    m_host->setPlaceholderText(tr("adres, user@adres lub nazwa z ~/.ssh/config"));
    m_port = new QSpinBox(sshPage);
    m_port->setRange(1, 65535);
    m_port->setValue(22);
    m_user = new QLineEdit(sshPage);
    m_user->setPlaceholderText(tr("domyślny (%1)").arg(qEnvironmentVariable("USER")));
    m_path = new QLineEdit(sshPage);
    m_path->setPlaceholderText(tr("katalog domowy"));
    m_path->setToolTip(tr("Katalog, w którym panel otworzy się po połączeniu."));

    auto *hostRow = new QHBoxLayout;
    hostRow->addWidget(m_host, 1);
    hostRow->addWidget(new QLabel(tr("Port:"), sshPage));
    hostRow->addWidget(m_port);

    auto *form = new QFormLayout(sshPage);
    form->setContentsMargins(0, 0, 0, 0);
    form->addRow(tr("Nazwa:"), m_name);
    form->addRow(tr("Host:"), hostRow);
    form->addRow(tr("Użytkownik:"), m_user);
    form->addRow(tr("Katalog startowy:"), m_path);
    auto *info = new QLabel(tr("<small>Panel pokaże pliki, dyski i kontenery Dockera tej maszyny, tak jakby Totaler "
                               "działał na niej. Logowanie: najpierw klucz SSH (~/.ssh, ssh-agent, ~/.ssh/config), "
                               "a jeśli serwer go nie przyjmie - zapyta o hasło. Hasła nie są zapisywane.</small>"),
                            sshPage);
    info->setWordWrap(true);
    form->addRow(info);

    m_pages = new QStackedWidget(this);
    m_pages->addWidget(sshPage);
    connect(m_type, qOverload<int>(&QComboBox::currentIndexChanged), m_pages, &QStackedWidget::setCurrentIndex);

    if (existing) {
        m_name->setText(existing->name);
        m_host->setText(existing->host);
        m_port->setValue(existing->port);
        m_user->setText(existing->user);
        m_path->setText(existing->remotePath);
    }

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton *saveConnect = buttons->addButton(tr("Zapisz i połącz"), QDialogButtonBox::AcceptRole);
    saveConnect->setIcon(QIcon::fromTheme(QStringLiteral("network-connect")));
    saveConnect->setDefault(true);
    QPushButton *saveOnly = buttons->addButton(tr("Zapisz"), QDialogButtonBox::ApplyRole);
    saveOnly->setIcon(QIcon::fromTheme(QStringLiteral("document-save")));

    auto tryAccept = [this](bool connectNow) {
        if (m_host->text().trimmed().isEmpty()) {
            m_host->setFocus();
            return;
        }
        m_connectNow = connectNow;
        accept();
    };
    connect(saveConnect, &QPushButton::clicked, this, [tryAccept]() { tryAccept(true); });
    connect(saveOnly, &QPushButton::clicked, this, [tryAccept]() { tryAccept(false); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *typeRow = new QFormLayout;
    typeRow->addRow(tr("Typ:"), m_type);
    auto *lay = new QVBoxLayout(this);
    lay->addLayout(typeRow);
    lay->addWidget(m_pages);
    lay->addStretch(1);
    lay->addWidget(buttons);
    resize(480, sizeHint().height());
    m_host->setFocus();
}

SshSite MediumDialog::site() const
{
    SshSite s;
    s.name = m_name->text().trimmed();
    s.host = m_host->text().trimmed();
    s.port = m_port->value();
    s.user = m_user->text().trimmed();
    s.remotePath = m_path->text().trimmed();
    const int at = s.host.indexOf('@'); // "user@host" w polu host
    if (at > 0 && s.user.isEmpty()) {
        s.user = s.host.left(at);
        s.host = s.host.mid(at + 1);
    }
    return s;
}

// ---------------------------------------------------------------------------
// ConnectionsDialog - zarzadzanie zapisanymi polaczeniami
// ---------------------------------------------------------------------------

ConnectionsDialog::ConnectionsDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Maszyny zdalne"));

    m_list = new QListWidget(this);
    auto *connectBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("network-connect")), tr("Połącz"), this);
    auto *addBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), tr("Dodaj..."), this);
    auto *editBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("document-edit")), tr("Edytuj..."), this);
    auto *delBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-delete")), tr("Usuń"), this);
    auto *closeBtn = new QPushButton(tr("Zamknij"), this);
    connectBtn->setDefault(true);

    auto *side = new QVBoxLayout;
    side->addWidget(connectBtn);
    side->addSpacing(8);
    side->addWidget(addBtn);
    side->addWidget(editBtn);
    side->addWidget(delBtn);
    side->addStretch(1);
    side->addWidget(closeBtn);

    auto *lay = new QHBoxLayout(this);
    lay->addWidget(m_list, 1);
    lay->addLayout(side);

    auto chooseCurrent = [this]() {
        QListWidgetItem *it = m_list->currentItem();
        if (!it)
            return;
        const int idx = it->data(Qt::UserRole).toInt();
        if (idx >= 0) {
            m_chosen = m_saved[idx];
        } else {
            m_chosen = SshSite();
            m_chosen.host = it->data(Qt::UserRole + 1).toString();
        }
        accept();
    };
    connect(connectBtn, &QPushButton::clicked, this, chooseCurrent);
    connect(m_list, &QListWidget::itemDoubleClicked, this, chooseCurrent);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(addBtn, &QPushButton::clicked, this, [this]() {
        MediumDialog dlg(this);
        if (dlg.exec() != QDialog::Accepted)
            return;
        SshSite::addOrUpdate(dlg.site());
        if (dlg.connectNow()) {
            m_chosen = dlg.site();
            accept();
            return;
        }
        reload();
    });
    connect(editBtn, &QPushButton::clicked, this, [this]() {
        const int idx = currentSavedIndex();
        if (idx < 0)
            return;
        const SshSite old = m_saved[idx];
        MediumDialog dlg(this, &old);
        if (dlg.exec() != QDialog::Accepted)
            return;
        SshSite::addOrUpdate(dlg.site(), &old);
        if (dlg.connectNow()) {
            m_chosen = dlg.site();
            accept();
            return;
        }
        reload();
    });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        const int idx = currentSavedIndex();
        if (idx < 0)
            return;
        if (QMessageBox::question(this, tr("Usuń"), tr("Usunąć maszynę \"%1\" z listy?").arg(m_saved[idx].title()))
            != QMessageBox::Yes)
            return;
        m_saved.removeAt(idx);
        SshSite::saveAll(m_saved);
        reload();
    });

    reload();
    resize(520, 320);
}

void ConnectionsDialog::reload()
{
    m_saved = SshSite::loadSaved();
    m_list->clear();
    for (int i = 0; i < m_saved.size(); ++i) {
        const SshSite &s = m_saved[i];
        QString text = s.title();
        if (!s.name.isEmpty())
            text += QStringLiteral("   (%1)").arg(s.address());
        if (Remote::isConnected(s))
            text += tr("   - połączony");
        auto *it = new QListWidgetItem(QIcon::fromTheme(QStringLiteral("network-server")), text, m_list);
        it->setData(Qt::UserRole, i);
    }
    for (const QString &h : SshSite::sshConfigHosts()) {
        auto *it = new QListWidgetItem(QIcon::fromTheme(QStringLiteral("network-server")),
                                       tr("%1   (z ~/.ssh/config)").arg(h), m_list);
        it->setData(Qt::UserRole, -1);
        it->setData(Qt::UserRole + 1, h);
    }
    if (m_list->count() > 0)
        m_list->setCurrentRow(0);
}

int ConnectionsDialog::currentSavedIndex() const
{
    QListWidgetItem *it = m_list->currentItem();
    if (!it)
        return -1;
    const int idx = it->data(Qt::UserRole).toInt();
    return idx >= 0 && idx < m_saved.size() ? idx : -1;
}
