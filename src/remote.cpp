#include "remote.h"
#include "docker.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHash>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressDialog>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

#include <cstdio>

namespace Remote {

namespace {

QString base()
{
    static const QString b = []() {
        QString r = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        if (r.isEmpty())
            r = QDir::tempPath();
        return r + QStringLiteral("/totaler-ssh");
    }();
    return b;
}

QString jsonFile(const QString &key) { return base() + '/' + key + QStringLiteral(".json"); }
QString mountDir(const QString &key) { return base() + '/' + key; }

// ssh bez zadnych wlasnych okienek z haslem (KDE ustawia SSH_ASKPASS=ksshaskpass) -
// to one powodowaly nieskonczone pytanie o haslo, gdy sesja wygasla.
QProcessEnvironment quietEnv()
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("SSH_ASKPASS"));
    env.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("never"));
    return env;
}

QStringList siteArgs(const SshSite &site)
{
    QStringList a = {QStringLiteral("-o"), QStringLiteral("ControlPath=") + base() + QStringLiteral("/ctl=%C"),
                     QStringLiteral("-p"), QString::number(site.port)};
    if (!site.user.isEmpty())
        a << QStringLiteral("-l") << site.user;
    return a;
}

QStringList clientArgs(const SshSite &site, bool tty)
{
    return siteArgs(site) + QStringList{QStringLiteral("-o"), QStringLiteral("ControlMaster=no"),
                                        QStringLiteral("-o"), QStringLiteral("BatchMode=yes"),
                                        QStringLiteral("-o"), QStringLiteral("ConnectTimeout=10"),
                                        tty ? QStringLiteral("-t") : QStringLiteral("-T"), site.host};
}

// 0 = nie zamontowane, 1 = zamontowane i dziala, 2 = martwe
int mountState(const QString &mp)
{
    QFile f(QStringLiteral("/proc/mounts"));
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    const QByteArray needle = ' ' + QFile::encodeName(mp) + ' ';
    for (const QByteArray &line : f.readAll().split('\n'))
        if (line.contains(needle))
            return QDir(mp).exists() && QDir(mp).isReadable() ? 1 : 2;
    return 0;
}

bool readMachine(const QString &key, Machine *m)
{
    QFile f(jsonFile(key));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.value("host").toString().isEmpty())
        return false;
    m->key = key;
    m->site.name = o.value("name").toString();
    m->site.host = o.value("host").toString();
    m->site.user = o.value("user").toString();
    m->site.port = o.value("port").toInt(22);
    m->site.remotePath = o.value("path").toString();
    m->home = o.value("home").toString();
    m->mountPoint = mountDir(key);
    return true;
}

void writeMachine(const QString &key, const SshSite &site, const QString &home)
{
    QDir().mkpath(base());
    QJsonObject o;
    o["name"] = site.name;
    o["host"] = site.host;
    o["user"] = site.user;
    o["port"] = site.port;
    o["path"] = site.remotePath;
    o["home"] = home;
    QFile f(jsonFile(key));
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

bool masterAlive(const SshSite &site)
{
    QProcess p;
    p.setProcessEnvironment(quietEnv());
    p.start(QStringLiteral("ssh"), siteArgs(site) + QStringList{QStringLiteral("-O"), QStringLiteral("check"), site.host});
    if (!p.waitForFinished(3000)) {
        p.kill();
        p.waitForFinished(500);
        return false;
    }
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

// Synchroniczne uruchomienie; z oknem postepu UI zyje i mozna anulowac.
bool runProcess(const QString &program, const QStringList &args, QByteArray *out, QString *error,
                QProgressDialog *progress, int timeoutMs,
                std::function<void(const QByteArray &partialOut)> onCancel = {})
{
    QProcess p;
    p.setProcessEnvironment(quietEnv());
    p.start(program, args);
    if (!p.waitForStarted(5000)) {
        if (error)
            *error = QObject::tr("Nie można uruchomić programu %1.").arg(program);
        return false;
    }
    p.closeWriteChannel();
    QElapsedTimer t;
    t.start();
    while (!p.waitForFinished(progress ? 50 : 500)) {
        if (p.state() == QProcess::NotRunning)
            break;
        if (progress) {
            QApplication::processEvents();
            if (progress->wasCanceled()) {
                if (onCancel)
                    onCancel(p.readAllStandardOutput());
                p.kill();
                p.waitForFinished(2000);
                if (error)
                    *error = QObject::tr("Anulowano.");
                return false;
            }
        } else if (timeoutMs > 0 && t.elapsed() > timeoutMs) {
            p.kill();
            p.waitForFinished(2000);
            if (error)
                *error = QObject::tr("Przekroczono czas oczekiwania na odpowiedź maszyny zdalnej.");
            return false;
        }
    }
    if (out)
        *out = p.readAllStandardOutput();
    const bool ok = p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    if (!ok && error) {
        *error = QString::fromLocal8Bit(p.readAllStandardError()).trimmed();
        if (p.exitCode() == 255 && error->isEmpty())
            *error = QObject::tr("Połączenie z maszyną zdalną zostało zerwane.");
    }
    return ok;
}

static const QByteArray kPidTag = "__totaler_pid=";

bool runSite(const SshSite &site, const QString &command, QByteArray *out, QString *error,
             QProgressDialog *progress, int timeoutMs)
{
    if (!progress)
        return runProcess(QStringLiteral("ssh"), clientArgs(site, false) + QStringList{command}, out, error, nullptr,
                          timeoutMs);
    // Z oknem postepu (cp, mv, docker cp): zabicie lokalnego ssh nie zatrzymuje polecenia na
    // maszynie (bez terminala nie dostaje SIGHUP). Polecenie podaje swoj PID, a przy
    // "Anuluj" zabijamy je na maszynie osobnym poleceniem.
    QByteArray raw;
    const bool ok = runProcess(QStringLiteral("ssh"),
                               clientArgs(site, false)
                                   + QStringList{QStringLiteral("echo %1$$; exec %2").arg(QLatin1String(kPidTag), command)},
                               &raw, error, progress, timeoutMs, [site](const QByteArray &partial) {
        const int i = partial.indexOf(kPidTag);
        if (i < 0)
            return;
        const QByteArray pid = partial.mid(i + kPidTag.size()).split('\n').value(0).trimmed();
        bool num = false;
        pid.toLongLong(&num);
        if (!num)
            return;
        // TERM dla polecenia i jego dzieci (np. docker cp -> nic, cp -> nic; sh -c -> potomkowie)
        runProcess(QStringLiteral("ssh"),
                   clientArgs(site, false)
                       + QStringList{QStringLiteral("pkill -TERM -P %1 2>/dev/null; kill -TERM %1 2>/dev/null; true")
                                         .arg(QString::fromLatin1(pid))},
                   nullptr, nullptr, nullptr, 10000);
    });
    if (out) {
        const int i = raw.indexOf(kPidTag);
        const int nl = i < 0 ? -1 : raw.indexOf('\n', i);
        *out = nl < 0 ? raw : raw.left(i) + raw.mid(nl + 1);
    }
    return ok;
}

bool isAuthError(const QString &err)
{
    return err.contains(QLatin1String("Permission denied"), Qt::CaseInsensitive)
        || err.contains(QLatin1String("Authentication failed"), Qt::CaseInsensitive)
        || err.contains(QLatin1String("Too many authentication failures"), Qt::CaseInsensitive)
        || err.contains(QLatin1String("No more authentication methods"), Qt::CaseInsensitive);
}

QString friendlyError(const QString &err)
{
    if (err.contains(QLatin1String("Connection closed by"), Qt::CaseInsensitive)
        || err.contains(QLatin1String("Connection reset by"), Qt::CaseInsensitive))
        return QObject::tr("Serwer zamknął połączenie. Często to chwilowa blokada po kilku nieudanych "
                           "logowaniach - spróbuj ponownie za minutę.\n\n%1").arg(err);
    return err;
}

bool askPassword(QWidget *parent, const SshSite &site, QString *user, QString *password, const QString &reason)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QObject::tr("Logowanie SSH"));
    auto *userEdit = new QLineEdit(*user, &dlg);
    userEdit->setPlaceholderText(qEnvironmentVariable("USER"));
    auto *passEdit = new QLineEdit(&dlg);
    passEdit->setEchoMode(QLineEdit::Password);
    auto *form = new QFormLayout;
    auto *head = new QLabel(QObject::tr("<b>%1</b><br><small>%2</small>")
                                .arg(site.title().toHtmlEscaped(), reason.toHtmlEscaped()), &dlg);
    head->setWordWrap(true);
    form->addRow(head);
    form->addRow(QObject::tr("Użytkownik:"), userEdit);
    form->addRow(QObject::tr("Hasło:"), passEdit);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto *lay = new QVBoxLayout(&dlg);
    lay->addLayout(form);
    lay->addWidget(buttons);
    dlg.resize(380, dlg.sizeHint().height());
    (user->isEmpty() ? static_cast<QWidget *>(userEdit) : passEdit)->setFocus();
    if (dlg.exec() != QDialog::Accepted)
        return false;
    *user = userEdit->text().trimmed();
    *password = passEdit->text();
    return true;
}

// Polaczenie glowne (ControlMaster) w tle. password == nullptr: tylko klucz.
// Odpowiedz na pytanie ssh (haslo, haslo klucza): ok=false - uzytkownik anulowal / brak odpowiedzi.
using Responder = std::function<QByteArray(const QString &prompt, bool *ok)>;

// Lokalny serwer dla pomocnika "totaler --askpass": haslo nie trafia do zmiennych
// srodowiskowych ani na dysk, a pytania ssh pokazuja sie jako okienka Totalera.
QLocalServer *askpassServer(QProcessEnvironment *env, Responder responder)
{
    const QString token = QString::number(QRandomGenerator::global()->generate64(), 16)
                          + QString::number(QRandomGenerator::global()->generate64(), 16);
    auto *server = new QLocalServer(qApp);
    server->setSocketOptions(QLocalServer::UserAccessOption);
    server->listen(QStringLiteral("totaler-askpass-%1-%2").arg(QCoreApplication::applicationPid()).arg(token.left(8)));
    QObject::connect(server, &QLocalServer::newConnection, server, [server, token, responder]() {
        while (QLocalSocket *c = server->nextPendingConnection()) {
            QObject::connect(c, &QLocalSocket::disconnected, c, &QObject::deleteLater);
            QObject::connect(c, &QLocalSocket::readyRead, c, [c, token, responder]() {
                if (c->property("busy").toBool())
                    return;
                const QByteArray all = c->peek(65536);
                if (all.count('\n') < 2)
                    return; // czekaj na token i pytanie
                c->setProperty("busy", true);
                const QByteArray got = c->readLine().trimmed();
                const QString prompt = QString::fromUtf8(QByteArray::fromBase64(c->readLine().trimmed()));
                QPointer<QLocalSocket> guard(c);
                bool ok = false;
                QByteArray answer;
                if (got == token.toLatin1())
                    answer = responder(prompt, &ok); // moze pokazac okienko
                if (!guard)
                    return;
                c->write(ok ? '+' + answer + '\n' : QByteArray("-\n"));
                c->flush();
                c->disconnectFromServer();
            });
        }
    });
    env->insert(QStringLiteral("SSH_ASKPASS"), QCoreApplication::applicationFilePath());
    env->insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("force"));
    env->insert(QStringLiteral("TOTALER_ASKPASS_SERVER"), server->fullServerName());
    env->insert(QStringLiteral("TOTALER_ASKPASS_TOKEN"), token);
    return server;
}

// Polaczenie glowne (ControlMaster) w tle.
// password == nullptr: logowanie kluczem; o haslo do klucza (passphrase) pyta okienko Totalera.
// done: cancelled = uzytkownik anulowal pytanie o haslo klucza.
void startMaster(const SshSite &site, QPointer<QWidget> parent, const QString *password,
                 std::function<void(bool ok, const QString &err, bool cancelled)> done)
{
    QDir().mkpath(base());
    const QString errFile = base() + QStringLiteral("/log=%1-%2")
                                         .arg(QCoreApplication::applicationPid())
                                         .arg(QRandomGenerator::global()->generate());
    QStringList args = siteArgs(site);
    args << QStringLiteral("-o") << QStringLiteral("ControlMaster=yes")
         << QStringLiteral("-o") << QStringLiteral("ControlPersist=yes")
         << QStringLiteral("-o") << QStringLiteral("ServerAliveInterval=15")
         << QStringLiteral("-o") << QStringLiteral("ServerAliveCountMax=3")
         << QStringLiteral("-o") << QStringLiteral("ConnectTimeout=10")
         << QStringLiteral("-o") << QStringLiteral("StrictHostKeyChecking=accept-new")
         << QStringLiteral("-o") << QStringLiteral("BatchMode=no")
         << QStringLiteral("-E") << errFile;
    QProcessEnvironment env = quietEnv();
    auto cancelled = std::make_shared<bool>(false);
    QLocalServer *server = nullptr;
    if (password) {
        // Haslo podawane tylko raz (zle haslo = blad, bez kolejnych pytan)
        auto served = std::make_shared<bool>(false);
        const QByteArray pw = password->toUtf8();
        server = askpassServer(&env, [served, pw](const QString &, bool *ok) {
            *ok = !*served;
            *served = true;
            return *ok ? pw : QByteArray();
        });
        args << QStringLiteral("-o") << QStringLiteral("PubkeyAuthentication=no")
             << QStringLiteral("-o") << QStringLiteral("NumberOfPasswordPrompts=1")
             << QStringLiteral("-o") << QStringLiteral("PreferredAuthentications=keyboard-interactive,password");
    } else {
        // Klucze (takze z haslem spoza ssh-agenta); o haslo do konta pytamy osobno, potem
        auto asked = std::make_shared<int>(0);
        const QString title = site.title();
        server = askpassServer(&env, [parent, cancelled, asked, title](const QString &prompt, bool *ok) {
            *ok = false;
            if (*cancelled || !parent || ++*asked > 6)
                return QByteArray();
            QApplication::restoreOverrideCursor();
            const QString text = QInputDialog::getText(parent, QObject::tr("Logowanie SSH - %1").arg(title),
                                                       prompt.trimmed().isEmpty() ? QObject::tr("Hasło klucza:") : prompt.trimmed(),
                                                       QLineEdit::Password, QString(), ok);
            QApplication::setOverrideCursor(Qt::BusyCursor);
            if (!*ok)
                *cancelled = true; // Anuluj = koniec laczenia, bez dalszych pytan
            return text.toUtf8();
        });
        args << QStringLiteral("-o") << QStringLiteral("PasswordAuthentication=no")
             << QStringLiteral("-o") << QStringLiteral("KbdInteractiveAuthentication=no");
    }
    args << QStringLiteral("-N") << QStringLiteral("-f") << site.host;

    auto *p = new QProcess(qApp);
    p->setProcessEnvironment(env);
    p->setStandardInputFile(QProcess::nullDevice());
    p->setStandardOutputFile(QProcess::nullDevice());
    p->setStandardErrorFile(QProcess::nullDevice());
    auto finish = [p, server, errFile, done, cancelled](bool ok, const QString &fallback) {
        QFile f(errFile);
        QString err;
        if (f.open(QIODevice::ReadOnly))
            err = QString::fromLocal8Bit(f.readAll()).trimmed();
        f.close();
        QFile::remove(errFile);
        if (server)
            server->deleteLater();
        p->deleteLater();
        done(ok, ok ? QString() : (err.isEmpty() ? fallback : err), !ok && *cancelled);
    };
    QObject::connect(p, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), qApp,
                     [finish](int code, QProcess::ExitStatus st) {
        finish(st == QProcess::NormalExit && code == 0, QObject::tr("Nie udało się połączyć."));
    });
    QObject::connect(p, &QProcess::errorOccurred, qApp, [finish](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish(false, QObject::tr("Nie znaleziono programu ssh (sudo apt install openssh-client)."));
    });
    p->start(QStringLiteral("ssh"), args);
}

void mountRoot(const SshSite &site, const QString &key, std::function<void(bool ok, const QString &err)> done)
{
    const QString mp = mountDir(key);
    QDir().mkpath(mp);
    const QString sshCmd = QStringLiteral("ssh -o ControlPath=%1/ctl=%C -o ControlMaster=no -o BatchMode=yes").arg(base());
    QStringList args = {(site.user.isEmpty() ? QString() : site.user + '@') + site.host + QStringLiteral(":/"), mp,
                        QStringLiteral("-p"), QString::number(site.port),
                        QStringLiteral("-o"), QStringLiteral("ssh_command=") + sshCmd,
                        QStringLiteral("-o"), QStringLiteral("idmap=user,dcache_timeout=1,ServerAliveInterval=15,ServerAliveCountMax=3")};
    auto *p = new QProcess(qApp);
    p->setProcessEnvironment(quietEnv());
    QObject::connect(p, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), qApp,
                     [p, done](int code, QProcess::ExitStatus st) {
        done(st == QProcess::NormalExit && code == 0, QString::fromLocal8Bit(p->readAllStandardError()).trimmed());
        p->deleteLater();
    });
    QObject::connect(p, &QProcess::errorOccurred, qApp, [p, done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            done(false, QObject::tr("Nie znaleziono programu sshfs (sudo apt install sshfs)."));
            p->deleteLater();
        }
    });
    p->start(QStringLiteral("sshfs"), args);
}

// Po zalogowaniu: katalog domowy, montowanie "/".
void finishConnect(const SshSite &site, Callback cb)
{
    const QString key = keyFor(site);
    QByteArray home;
    runSite(site, QStringLiteral("printf %s \"$HOME\""), &home, nullptr, nullptr, 15000);
    writeMachine(key, site, QString::fromUtf8(home).trimmed());
    mountRoot(site, key, [key, cb](bool ok, const QString &err) {
        QApplication::restoreOverrideCursor();
        if (!ok) {
            QFile::remove(jsonFile(key));
            QDir().rmdir(mountDir(key));
            cb(QString(), err.isEmpty() ? QObject::tr("sshfs: nieznany błąd") : err);
            return;
        }
        cb(key, QString());
    });
}

void passwordLoop(SshSite site, QPointer<QWidget> parent, const QString &reason, Callback cb)
{
    QString user = site.user, password;
    if (!parent || !askPassword(parent, site, &user, &password, reason)) {
        cb(QString(), QString()); // anulowane - bez komunikatu i bez kolejnych pytan
        return;
    }
    site.user = user;
    QApplication::setOverrideCursor(Qt::BusyCursor);
    startMaster(site, parent, &password, [site, parent, cb](bool ok, const QString &err, bool) {
        if (ok) {
            finishConnect(site, cb);
            return;
        }
        QApplication::restoreOverrideCursor();
        if (isAuthError(err))
            passwordLoop(site, parent, QObject::tr("Błędny użytkownik lub hasło."), cb);
        else
            cb(QString(), friendlyError(err));
    });
}

QHash<QString, QPair<qint64, bool>> &aliveCache()
{
    static QHash<QString, QPair<qint64, bool>> c;
    return c;
}

} // namespace

// ---------------------------------------------------------------------------
// Sciezki
// ---------------------------------------------------------------------------

QString keyFor(const SshSite &site)
{
    return site.mountDirName();
}

QString keyOf(const QString &path)
{
    QString container;
    if (Vfs::parseDocker(path, &container, nullptr)) {
        const int colon = container.indexOf(':');
        return colon > 0 ? container.left(colon) : QString();
    }
    const QString b = base() + '/';
    if (!path.startsWith(b))
        return QString();
    const QString rest = path.mid(b.size());
    const QString key = rest.section('/', 0, 0);
    // Klucz maszyny (SshSite::mountDirName) ma tylko [A-Za-z0-9@._-]; gniazda i logi ssh maja w nazwie '='
    if (key.isEmpty() || key.endsWith(QLatin1String(".json")) || key.contains('='))
        return QString();
    return key;
}

bool isRemote(const QString &path)
{
    return !Vfs::isDocker(path) && !keyOf(path).isEmpty();
}

bool isMountRoot(const QString &path)
{
    const QString key = keyOf(path);
    return !key.isEmpty() && !Vfs::isDocker(path) && QDir::cleanPath(path) == mountDir(key);
}

QString remotePath(const QString &path)
{
    const QString key = keyOf(path);
    if (key.isEmpty() || Vfs::isDocker(path))
        return path;
    const QString rest = QDir::cleanPath(path).mid(mountDir(key).size());
    return rest.isEmpty() ? QStringLiteral("/") : rest;
}

QString localPath(const QString &key, const QString &remote)
{
    if (key.isEmpty())
        return remote;
    const QString r = QDir::cleanPath(QStringLiteral("/") + remote);
    return r == QLatin1String("/") ? mountDir(key) : mountDir(key) + r;
}

QString displayPath(const QString &path)
{
    if (Vfs::isDocker(path)) {
        // docker://klucz:kontener/x -> docker://kontener/x (maszyne pokazuje pasek dyskow)
        QString container, inner;
        Vfs::parseDocker(path, &container, &inner);
        const int colon = container.indexOf(':');
        return colon > 0 ? Vfs::dockerPath(container.mid(colon + 1), inner) : path;
    }
    const QString key = keyOf(path);
    if (key.isEmpty())
        return path;
    Machine m;
    const QString title = machine(key, &m) ? m.title() : key;
    return title + ':' + remotePath(path);
}

QString scpPath(const QString &path)
{
    const QString key = keyOf(path);
    Machine m;
    if (key.isEmpty() || Vfs::isDocker(path) || !machine(key, &m))
        return displayPath(path);
    return (m.site.user.isEmpty() ? QString() : m.site.user + '@') + m.site.host + ':' + remotePath(path);
}

QString fromInput(const QString &text, const QString &currentPath)
{
    const QString key = keyOf(currentPath);
    QString t = text.trimmed();
    // Sciezka na tym komputerze niezaleznie od maszyny panelu: "local:/x", "lokalnie:~/x", "file:///x"
    if (t.startsWith(QLatin1String("file://")))
        return QUrl(t).toLocalFile();
    for (const QLatin1String prefix : {QLatin1String("local:"), QLatin1String("lokalnie:")}) {
        if (t.startsWith(prefix, Qt::CaseInsensitive)) {
            const QString rest = t.mid(prefix.size());
            if (rest.startsWith('~'))
                return QDir::cleanPath(QDir::homePath() + rest.mid(1));
            return rest.isEmpty() ? QDir::homePath() : QDir::cleanPath(QStringLiteral("/") + rest);
        }
    }
    if (t.startsWith(QLatin1String("docker://"))) {
        QString container, inner;
        if (!key.isEmpty() && Vfs::parseDocker(t, &container, &inner) && !container.contains(':'))
            return Vfs::dockerPath(key + ':' + container, inner);
        return t;
    }
    // "nazwa:/sciezka" albo "user@host:/sciezka"
    const int colon = t.indexOf(QLatin1String(":/"));
    if (colon > 0 && !t.left(colon).contains('/')) {
        const QString who = t.left(colon);
        for (const Machine &m : connected()) {
            if (who == m.title() || who == m.key || who == m.site.host
                || who == m.site.user + '@' + m.site.host)
                return localPath(m.key, t.mid(colon + 1));
        }
    }
    // Na tym komputerze (takze w jego kontenerach) "/x" to sciezka lokalna
    if (key.isEmpty()) {
        if (t.startsWith('~'))
            return QDir::cleanPath(QDir::homePath() + t.mid(1));
        return t;
    }
    // Na maszynie zdalnej i w jej kontenerach: "/x" i "~/x" oznaczaja sciezki na tej maszynie
    if (t.startsWith('~')) {
        Machine m;
        const QString home = machine(key, &m) && !m.home.isEmpty() ? m.home : QStringLiteral("/");
        return localPath(key, home + t.mid(1));
    }
    if (t.startsWith('/'))
        return localPath(key, t);
    return t;
}

// ---------------------------------------------------------------------------
// Maszyny
// ---------------------------------------------------------------------------

bool machine(const QString &key, Machine *out)
{
    return !key.isEmpty() && readMachine(key, out);
}

bool alive(const QString &key)
{
    Machine m;
    if (!machine(key, &m))
        return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    auto &cache = aliveCache();
    auto it = cache.find(key);
    if (it != cache.end() && now - it->first < 2000)
        return it->second;
    const bool ok = masterAlive(m.site) && mountState(m.mountPoint) == 1;
    cache.insert(key, qMakePair(now, ok));
    return ok;
}

QList<Machine> connected()
{
    QList<Machine> out;
    const QStringList files = QDir(base()).entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString &f : files) {
        Machine m;
        const QString key = f.left(f.size() - 5);
        if (readMachine(key, &m) && alive(key))
            out << m;
    }
    return out;
}

bool isConnected(const SshSite &site)
{
    return alive(keyFor(site));
}

QString homeOf(const QString &key)
{
    Machine m;
    if (!machine(key, &m))
        return QDir::homePath();
    return localPath(key, m.home.isEmpty() ? QStringLiteral("/") : m.home);
}

void connect(const SshSite &site, QWidget *parent, Callback cb)
{
    const QString key = keyFor(site);
    aliveCache().remove(key);
    if (alive(key)) {
        cb(key, QString());
        return;
    }
    // Pozostalosci: martwe albo stare montowanie (np. z poprzedniej wersji - SCP katalogu domowego)
    if (mountState(mountDir(key)) != 0)
        QProcess::execute(QStringLiteral("fusermount3"), {QStringLiteral("-uz"), mountDir(key)});

    QPointer<QWidget> guard(parent);
    QApplication::setOverrideCursor(Qt::BusyCursor);
    if (masterAlive(site)) { // polaczenie dziala, brakuje tylko montowania
        finishConnect(site, cb);
        return;
    }
    startMaster(site, guard, nullptr, [site, guard, cb](bool ok, const QString &err, bool cancelled) {
        if (ok) {
            finishConnect(site, cb);
            return;
        }
        QApplication::restoreOverrideCursor();
        if (cancelled) {
            cb(QString(), QString()); // anulowane pytanie o haslo klucza
            return;
        }
        if (isAuthError(err) && err.contains(QLatin1String("(publickey)")))
            cb(QString(), QObject::tr("Serwer przyjmuje tylko logowanie kluczem, a żaden z Twoich kluczy "
                                      "nie został przyjęty (sprawdź ~/.ssh i ssh-agent).\n\n%1").arg(err));
        else if (isAuthError(err))
            passwordLoop(site, guard, QObject::tr("Logowanie kluczem nie powiodło się - podaj hasło."), cb);
        else
            cb(QString(), friendlyError(err));
    });
}

void cleanupStale()
{
    // Montowania sshfs z poprzedniej wersji (SCP: "reconnect" + okienko hasla KDE - to one
    // w nieskonczonosc pytaly o haslo) oraz martwe polaczenia - odmontuj i posprzataj.
    QFile f(QStringLiteral("/proc/mounts"));
    if (f.open(QIODevice::ReadOnly)) {
        const QByteArray prefix = QFile::encodeName(base()) + '/';
        for (const QByteArray &line : f.readAll().split('\n')) {
            const QList<QByteArray> parts = line.split(' ');
            if (parts.size() < 3 || !parts[1].startsWith(prefix))
                continue;
            QString mp = QFile::decodeName(parts[1]);
            mp.replace(QLatin1String("\\040"), QLatin1String(" "));
            const QString key = mp.mid(base().size() + 1).section('/', 0, 0);
            Machine m;
            if (!readMachine(key, &m)) {
                QProcess::execute(QStringLiteral("fusermount3"), {QStringLiteral("-uz"), mp});
                QDir().rmdir(mp);
            }
        }
    }
    const QStringList files = QDir(base()).entryList({QStringLiteral("*.json")}, QDir::Files);
    for (const QString &file : files) {
        const QString key = file.left(file.size() - 5);
        Machine m;
        if (readMachine(key, &m) && !masterAlive(m.site))
            disconnect(key);
    }
}

void disconnect(const QString &key)
{
    if (key.isEmpty() || key.contains('/'))
        return;
    Machine m;
    const bool known = machine(key, &m);
    if (mountState(mountDir(key)) != 0)
        QProcess::execute(QStringLiteral("fusermount3"), {QStringLiteral("-uz"), mountDir(key)});
    if (known) {
        QProcess p;
        p.setProcessEnvironment(quietEnv());
        p.start(QStringLiteral("ssh"), siteArgs(m.site) + QStringList{QStringLiteral("-O"), QStringLiteral("exit"), m.site.host});
        p.waitForFinished(3000);
    }
    QFile::remove(jsonFile(key));
    QDir().rmdir(mountDir(key));
    aliveCache().remove(key);
}

// ---------------------------------------------------------------------------
// Polecenia
// ---------------------------------------------------------------------------

QString shellQuote(const QString &s)
{
    QString q = s;
    q.replace(QLatin1Char('\''), QLatin1String("'\\''"));
    return QLatin1Char('\'') + q + QLatin1Char('\'');
}

QStringList sshArgs(const QString &key, bool tty)
{
    Machine m;
    if (!machine(key, &m))
        return {};
    return clientArgs(m.site, tty);
}

bool run(const QString &key, const QString &command, QByteArray *out, QString *error,
         QProgressDialog *progress, int timeoutMs)
{
    Machine m;
    if (!machine(key, &m)) {
        if (error)
            *error = QObject::tr("Brak połączenia z maszyną zdalną.");
        return false;
    }
    return runSite(m.site, command, out, error, progress, timeoutMs);
}

bool copy(const QString &src, const QString &dst, QProgressDialog *progress, QString *error)
{
    const QString key = keyOf(src);
    const QString rs = remotePath(src), rd = remotePath(dst);
    if (progress) {
        progress->setLabelText(displayPath(src));
        QApplication::processEvents();
    }
    // Istniejacy katalog docelowy: polacz zawartosc (jak przy kopiowaniu lokalnym)
    const bool merge = QFileInfo(src).isDir() && QFileInfo(dst).isDir();
    const QString cmd = QStringLiteral("cp -a -- %1 %2")
                            .arg(shellQuote(merge ? rs + QStringLiteral("/.") : rs), shellQuote(rd));
    return run(key, cmd, nullptr, error, progress, 0);
}

bool move(const QString &src, const QString &dst, QProgressDialog *progress, QString *error)
{
    if (!QFileInfo::exists(dst) && !QFileInfo(dst).isSymLink()) {
        if (progress) {
            progress->setLabelText(displayPath(src));
            QApplication::processEvents();
        }
        return run(keyOf(src), QStringLiteral("mv -- %1 %2").arg(shellQuote(remotePath(src)), shellQuote(remotePath(dst))),
                   nullptr, error, progress, 0);
    }
    return copy(src, dst, progress, error) && remove(src, error);
}

bool remove(const QString &path, QString *error)
{
    const QString r = remotePath(path);
    if (r == QLatin1String("/") || r.isEmpty()) {
        if (error)
            *error = QObject::tr("Odmowa usunięcia katalogu głównego maszyny zdalnej.");
        return false;
    }
    return run(keyOf(path), QStringLiteral("rm -rf -- %1").arg(shellQuote(r)), nullptr, error, nullptr, 0);
}

bool trash(const QString &path, QString *error)
{
    return run(keyOf(path), QStringLiteral("gio trash -- %1").arg(shellQuote(remotePath(path))), nullptr, error);
}

qint64 diskUsage(const QString &path)
{
    QByteArray out;
    const QString q = shellQuote(remotePath(path));
    // GNU du: bajty; busybox: kilobajty
    if (!run(keyOf(path), QStringLiteral("s=$(du -sb -- %1 2>/dev/null | cut -f1); "
                                                    "if [ -n \"$s\" ]; then echo \"$s\"; "
                                                    "else echo K$(du -sk -- %1 2>/dev/null | cut -f1); fi").arg(q),
             &out, nullptr, nullptr, 0))
        return -1;
    const QByteArray v = out.trimmed().split('\t').value(0).trimmed();
    if (v.startsWith('K'))
        return v.mid(1).toLongLong() * 1024;
    bool ok = false;
    const qint64 n = v.toLongLong(&ok);
    return ok ? n : -1;
}

qint64 freeSpace(const QString &path)
{
    QByteArray out;
    const QString q = shellQuote(remotePath(path));
    if (!run(keyOf(path), QStringLiteral("df -Pk -- %1 | tail -n 1").arg(q), &out, nullptr, nullptr, 10000))
        return -1;
    const QList<QByteArray> f = out.simplified().split(' ');
    return f.size() >= 4 ? f[3].toLongLong() * 1024 : -1;
}

// ---------------------------------------------------------------------------
// Pomocnik SSH_ASKPASS
// ---------------------------------------------------------------------------

int askpassMain(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QString server = qEnvironmentVariable("TOTALER_ASKPASS_SERVER");
    const QByteArray token = qgetenv("TOTALER_ASKPASS_TOKEN");
    if (server.isEmpty() || token.isEmpty())
        return 1;
    const QByteArray prompt = argc > 1 ? QByteArray(argv[1]) : QByteArray();
    QLocalSocket s;
    s.connectToServer(server);
    if (!s.waitForConnected(5000))
        return 1;
    s.write(token + '\n' + prompt.toBase64() + '\n');
    s.flush();
    // Odpowiedz moze chwile potrwac - uzytkownik wpisuje haslo w okienku Totalera
    QByteArray reply;
    while (!reply.contains('\n') && s.state() == QLocalSocket::ConnectedState && s.waitForReadyRead(15 * 60 * 1000))
        reply += s.readAll();
    reply += s.readAll();
    reply = reply.left(reply.indexOf('\n'));
    if (!reply.startsWith('+'))
        return 1; // anulowane albo haslo juz bylo podane (bledne) - nie pytaj drugi raz
    reply = reply.mid(1);
    fwrite(reply.constData(), 1, size_t(reply.size()), stdout);
    fputc('\n', stdout);
    return 0;
}

}
