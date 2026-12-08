#include "drivemanager.h"
#include "remote.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QProcess>
#include <QRegularExpression>
#include <QStorageInfo>

#include <algorithm>

// ---------------- Drive ----------------

static QString formatSize(qint64 bytes)
{
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeSIFormat);
}

QString Drive::displayName() const
{
    switch (kind) {
    case Root: return QStringLiteral("/");
    case Home: return QStringLiteral("~");
    default: break;
    }
    if (!label.isEmpty())
        return label;
    // Bez etykiety punkt montowania to zwykle UUID (np. 3CD6EE2C40E2E0B3) - czytelniej: "NTFS 1,3 TB"
    if (!fsType.isEmpty() && size > 0)
        return QStringLiteral("%1 %2").arg(fsType.toUpper(), formatSize(size));
    if (mounted && !mountPoint.isEmpty())
        return QFileInfo(mountPoint).fileName();
    if (!fsType.isEmpty())
        return QStringLiteral("%1 %2").arg(fsType.toUpper(), formatSize(size));
    return device;
}

QString Drive::description() const
{
    QStringList parts;
    if (kind == Home)
        return QObject::tr("Katalog domowy\n%1").arg(Remote::displayPath(mountPoint));
    if (!device.isEmpty())
        parts << device;
    if (!model.isEmpty())
        parts << model;
    if (!fsType.isEmpty())
        parts << fsType;
    if (size > 0)
        parts << formatSize(size);
    QString text = parts.join(QStringLiteral(", "));
    if (mounted) {
        if (machine.isEmpty()) {
            QStorageInfo st(mountPoint);
            text += QObject::tr("\n%1\nwolne: %2 z %3").arg(mountPoint, formatSize(st.bytesAvailable()),
                                                            formatSize(st.bytesTotal()));
        } else {
            text += '\n' + Remote::displayPath(mountPoint);
        }
    } else {
        text += QObject::tr("\nniezamontowany - kliknij, aby zamontować");
    }
    return text;
}

QIcon Drive::icon() const
{
    const QIcon fallback = QIcon::fromTheme(QStringLiteral("drive-harddisk"));
    switch (kind) {
    case Root:      return QIcon::fromTheme(QStringLiteral("drive-harddisk-root"), fallback);
    case Home:      return QIcon::fromTheme(QStringLiteral("user-home"), fallback);
    case Removable: return QIcon::fromTheme(QStringLiteral("drive-removable-media-usb"),
                                            QIcon::fromTheme(QStringLiteral("drive-removable-media"), fallback));
    case Optical:   return QIcon::fromTheme(QStringLiteral("media-optical"), fallback);
    case Network:   return QIcon::fromTheme(QStringLiteral("folder-network"), fallback);
    default:        return fallback;
    }
}

bool Drive::showInBar() const
{
    return kind == Root || kind == Home || mounted || kind == Removable || kind == Optical;
}

bool Drive::canUnmount() const
{
    return mounted && kind != Root && kind != Home && (!device.isEmpty() || kind == Network)
        && mountPoint != QStringLiteral("/"); // na maszynie zdalnej bez roota - tylko montowania udisks
}

// ---------------- DriveManager ----------------

DriveManager *DriveManager::instance()
{
    static DriveManager *mgr = new DriveManager;
    return mgr;
}

DriveManager::DriveManager(QObject *parent)
    : QObject(parent)
{
    m_timer.setInterval(3000);
    connect(&m_timer, &QTimer::timeout, this, &DriveManager::refresh);
    m_timer.start();

    // Zanim lsblk odpowie - przynajmniej / i ~
    Drive root;
    root.kind = Drive::Root;
    root.mountPoint = QStringLiteral("/");
    root.mounted = true;
    Drive home;
    home.kind = Drive::Home;
    home.mountPoint = QDir::homePath();
    home.mounted = true;
    m_state[QString()].drives = {root, home};

    refresh();
}

void DriveManager::refreshDocker()
{
    if (m_dockerProc || !Docker::available())
        return;
    m_dockerProc = new QProcess(this);
    connect(m_dockerProc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, [this](int code) {
        QList<Docker::Container> list;
        if (code == 0) {
            for (const QByteArray &line : m_dockerProc->readAllStandardOutput().split('\n')) {
                const QList<QByteArray> f = line.split('\t');
                if (f.size() >= 4)
                    list << Docker::Container{QString::fromUtf8(f[0]), QString::fromUtf8(f[1]),
                                              QString::fromUtf8(f[2]), QString::fromUtf8(f[3])};
            }
        }
        m_dockerProc->deleteLater();
        m_dockerProc = nullptr;

        State &st = m_state[QString()];
        store(QString(), st.drives, &list);
    });
    connect(m_dockerProc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            m_dockerProc->deleteLater();
            m_dockerProc = nullptr;
        }
    });
    m_dockerProc->start(QStringLiteral("docker"),
                        {QStringLiteral("ps"), QStringLiteral("--format"),
                         QStringLiteral("{{.ID}}\t{{.Names}}\t{{.Image}}\t{{.Status}}")});
}

QVector<Drive> DriveManager::drives(const QString &key) const
{
    return m_state.value(key).drives;
}

QList<Docker::Container> DriveManager::containers(const QString &key) const
{
    return m_state.value(key).containers;
}

void DriveManager::forget(const QString &key)
{
    if (key.isEmpty())
        return;
    auto it = m_state.find(key);
    if (it == m_state.end())
        return;
    if (it->proc)
        it->proc->disconnect(this);
    m_state.erase(it);
    emit changed();
}

void DriveManager::store(const QString &key, const QVector<Drive> &drives, const QList<Docker::Container> *containers)
{
    State &st = m_state[key];
    st.drives = drives;
    if (containers)
        st.containers = *containers;
    QString sig;
    for (const Drive &d : st.drives)
        sig += d.device + '|' + d.mountPoint + '|' + d.label + '|' + QString::number(d.size) + '\n';
    for (const Docker::Container &c : st.containers)
        sig += c.id + c.name + '\n';
    if (sig != st.signature) {
        st.signature = sig;
        emit changed();
    }
}

static const char *kLsblkCols = "NAME,PKNAME,LABEL,SIZE,FSTYPE,MOUNTPOINT,HOTPLUG,RM,TYPE,MODEL";
static const char *kSplit = "---totaler-split---";

// Dyski i kontenery maszyny zdalnej - jednym poleceniem przez jej polaczenie SSH.
void DriveManager::refreshRemote(const QString &key)
{
    State &st = m_state[key];
    if (st.proc)
        return;
    const QStringList base = Remote::sshArgs(key);
    if (base.isEmpty())
        return;
    const QString cmd = QStringLiteral("lsblk -J -p -b -e 7 -o %1 2>/dev/null; echo %2; "
                                       "docker ps --format '{{.ID}}\t{{.Names}}\t{{.Image}}\t{{.Status}}' 2>/dev/null; true")
                            .arg(QLatin1String(kLsblkCols), QLatin1String(kSplit));
    auto *p = new QProcess(this);
    st.proc = p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("SSH_ASKPASS"));
    env.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("never"));
    p->setProcessEnvironment(env);
    connect(p, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, [this, p, key](int code) {
        p->deleteLater();
        auto it = m_state.find(key);
        if (it == m_state.end() || it->proc != p)
            return;
        it->proc = nullptr;
        if (code != 0)
            return; // polaczenie zerwane - zostaje ostatnia znana lista
        const QByteArray out = p->readAllStandardOutput();
        const int split = out.indexOf(kSplit);
        const QByteArray json = split < 0 ? out : out.left(split);
        QList<Docker::Container> list;
        if (split >= 0) {
            for (const QByteArray &line : out.mid(split + int(qstrlen(kSplit))).split('\n')) {
                const QList<QByteArray> f = line.split('\t');
                if (f.size() >= 4)
                    list << Docker::Container{QString::fromUtf8(f[0]), QString::fromUtf8(f[1]),
                                              QString::fromUtf8(f[2]), QString::fromUtf8(f[3])};
            }
        }
        store(key, parse(json, key), &list);
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, key](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        p->deleteLater();
        auto it = m_state.find(key);
        if (it != m_state.end() && it->proc == p)
            it->proc = nullptr;
    });
    p->start(QStringLiteral("ssh"), base + QStringList{cmd});
}

void DriveManager::refresh()
{
    refreshDocker();
    // Maszyny zdalne: polaczone teraz; rozlaczone znikaja
    QStringList keys;
    for (const Remote::Machine &m : Remote::connected()) {
        keys << m.key;
        if (!m_state.contains(m.key)) // zanim lsblk odpowie - przynajmniej / i ~
            store(m.key, parse(QByteArray(), m.key), nullptr);
        refreshRemote(m.key);
    }
    for (const QString &k : m_state.keys())
        if (!k.isEmpty() && !keys.contains(k))
            forget(k);

    if (m_proc)
        return; // poprzednie odswiezanie jeszcze trwa
    m_proc = new QProcess(this);
    connect(m_proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, [this](int code) {
        if (code == 0)
            store(QString(), parse(m_proc->readAllStandardOutput(), QString()), nullptr);
        m_proc->deleteLater();
        m_proc = nullptr;
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            store(QString(), parse(QByteArray(), QString()), nullptr); // brak lsblk - tylko zamontowane wolumeny
            m_proc->deleteLater();
            m_proc = nullptr;
        }
    });
    m_proc->start(QStringLiteral("lsblk"),
                  {QStringLiteral("-J"), QStringLiteral("-p"), QStringLiteral("-b"), QStringLiteral("-e"), QStringLiteral("7"),
                   QStringLiteral("-o"), QLatin1String(kLsblkCols)});
}

static bool jsonBool(const QJsonValue &v)
{
    return v.isBool() ? v.toBool() : v.toString() == QLatin1String("1");
}

QVector<Drive> DriveManager::parse(const QByteArray &json, const QString &key) const
{
    const bool remote = !key.isEmpty();
    Drive root;
    root.kind = Drive::Root;
    root.machine = key;
    root.mountPoint = remote ? Remote::localPath(key, QStringLiteral("/")) : QStringLiteral("/");
    root.mounted = true;
    Drive home;
    home.kind = Drive::Home;
    home.machine = key;
    home.mountPoint = remote ? Remote::homeOf(key) : QDir::homePath();
    home.mounted = true;

    QVector<Drive> list;
    QStringList seenMounts;

    static const QStringList skipFs = {QStringLiteral("swap"), QStringLiteral("LVM2_member"),
                                       QStringLiteral("crypto_LUKS"), QStringLiteral("linux_raid_member"),
                                       QStringLiteral("squashfs")};

    std::function<void(const QJsonArray &, bool, const QString &)> walk =
        [&](const QJsonArray &arr, bool parentRemovable, const QString &parentModel) {
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            const bool removable = parentRemovable || jsonBool(o.value("rm")) || jsonBool(o.value("hotplug"));
            const QString model = o.value("model").toString().trimmed().isEmpty()
                                      ? parentModel : o.value("model").toString().trimmed();
            const QString type = o.value("type").toString();
            const QString fs = o.value("fstype").toString();
            const QString mp = o.value("mountpoint").toString();
            const qint64 size = o.value("size").toVariant().toLongLong();

            if (!fs.isEmpty() && !skipFs.contains(fs)) {
                Drive d;
                d.device = o.value("name").toString();
                d.parentDevice = o.value("pkname").toString();
                d.label = o.value("label").toString();
                d.model = model;
                d.fsType = fs;
                d.size = size;
                d.machine = key;
                d.mountPoint = remote && !mp.isEmpty() ? Remote::localPath(key, mp) : mp;
                d.mounted = !mp.isEmpty();

                if (mp == QLatin1String("/")) {
                    root.device = d.device;
                    root.fsType = d.fsType;
                    root.size = d.size;
                    root.model = d.model;
                } else if (mp.startsWith(QLatin1String("/boot")) || mp.startsWith(QLatin1String("/snap"))
                           || mp.startsWith(QLatin1Char('['))) {
                    // pomijamy
                } else if (!d.mounted && !removable && size < 1000LL * 1000 * 1000) {
                    // male niezamontowane partycje systemowe (EFI, recovery) - pomijamy
                } else {
                    d.kind = type == QLatin1String("rom") ? Drive::Optical
                           : removable ? Drive::Removable : Drive::Internal;
                    list << d;
                    if (d.mounted)
                        seenMounts << d.mountPoint;
                }
            }
            walk(o.value("children").toArray(), removable, model);
        }
    };
    walk(QJsonDocument::fromJson(json).object().value("blockdevices").toArray(), false, QString());

    // Zasoby sieciowe i inne zamontowane rzeczy spoza lsblk
    static const QStringList netFs = {QStringLiteral("nfs"), QStringLiteral("nfs4"), QStringLiteral("cifs"),
                                      QStringLiteral("smb3"), QStringLiteral("fuse.sshfs"),
                                      QStringLiteral("fuse.rclone"), QStringLiteral("davfs")};
    for (const QStorageInfo &v : remote ? QList<QStorageInfo>() : QStorageInfo::mountedVolumes()) {
        if (!v.isValid() || !v.isReady())
            continue;
        const QString mp = v.rootPath();
        if (mp.contains(QLatin1String("/totaler-ssh/")))
            continue; // maszyny zdalne maja wlasny pasek dyskow
        const QString fs = QString::fromLatin1(v.fileSystemType());
        if (mp == QLatin1String("/") || seenMounts.contains(mp))
            continue;
        const bool isNet = netFs.contains(fs);
        const bool userPlace = mp.startsWith(QLatin1String("/media/")) || mp.startsWith(QLatin1String("/mnt/"))
                               || mp.startsWith(QLatin1String("/run/media/"));
        if (!isNet && !userPlace)
            continue;
        Drive d;
        d.kind = isNet ? Drive::Network : Drive::Internal;
        d.label = v.displayName() == mp ? QFileInfo(mp).fileName() : v.displayName();
        if (fs == QLatin1String("fuse.sshfs")) {
            d.label = QString::fromLocal8Bit(v.device()); // user@host:/sciezka
            if (d.label.endsWith(':'))
                d.label.chop(1);
        }
        d.fsType = fs;
        d.mountPoint = mp;
        d.mounted = true;
        d.size = v.bytesTotal();
        list << d;
    }

    auto rank = [](const Drive &d) {
        if (d.mounted && d.kind == Drive::Internal) return 0;
        if (d.kind == Drive::Removable || d.kind == Drive::Optical) return 1;
        if (d.kind == Drive::Network) return 2;
        return 3; // niezamontowane wewnetrzne
    };
    std::stable_sort(list.begin(), list.end(), [&](const Drive &a, const Drive &b) {
        if (rank(a) != rank(b))
            return rank(a) < rank(b);
        return a.device < b.device;
    });
    list.prepend(home);
    list.prepend(root);
    return list;
}

static void runTool(QObject *ctx, const QString &program, const QStringList &args,
                    std::function<void(bool ok, const QString &out, const QString &err)> done)
{
    auto *p = new QProcess(ctx);
    QObject::connect(p, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), ctx,
                     [p, done](int code, QProcess::ExitStatus st) {
        done(st == QProcess::NormalExit && code == 0,
             QString::fromLocal8Bit(p->readAllStandardOutput()).trimmed(),
             QString::fromLocal8Bit(p->readAllStandardError()).trimmed());
        p->deleteLater();
    });
    QObject::connect(p, &QProcess::errorOccurred, ctx, [p, done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            done(false, QString(), QObject::tr("Nie znaleziono programu %1.").arg(p->program()));
            p->deleteLater();
        }
    });
    p->start(program, args);
}

static void runUdisks(QObject *ctx, const QStringList &args,
                      std::function<void(bool ok, const QString &out, const QString &err)> done)
{
    runTool(ctx, QStringLiteral("udisksctl"), args, done);
}

void DriveManager::mount(const Drive &drive, Callback cb)
{
    if (drive.mounted) {
        cb(drive.mountPoint, QString());
        return;
    }
    if (!drive.machine.isEmpty()) {
        // na maszynie zdalnej: udisksctl przez SSH (zadziala, jesli polkit tam na to pozwala)
        const QString key = drive.machine;
        runTool(this, QStringLiteral("ssh"),
                Remote::sshArgs(key) + QStringList{QStringLiteral("udisksctl mount --no-user-interaction -b ")
                                                   + Remote::shellQuote(drive.device)},
                [this, cb, key](bool ok, const QString &out, const QString &err) {
            if (!ok) {
                cb(QString(), tr("Na maszynie zdalnej montowanie wymaga uprawnień administratora.\n\n%1")
                                  .arg(err.isEmpty() ? out : err));
                return;
            }
            const QRegularExpressionMatch m = QRegularExpression(QStringLiteral(" at (.+?)\\.?$")).match(out);
            refresh();
            cb(m.hasMatch() ? Remote::localPath(key, m.captured(1)) : QString(), QString());
        });
        return;
    }
    runUdisks(this, {QStringLiteral("mount"), QStringLiteral("-b"), drive.device},
              [this, cb](bool ok, const QString &out, const QString &err) {
        if (!ok) {
            cb(QString(), err.isEmpty() ? out : err);
            return;
        }
        // "Mounted /dev/sdb1 at /media/user/PENDRIVE"
        const QRegularExpressionMatch m = QRegularExpression(QStringLiteral(" at (.+?)\\.?$")).match(out);
        refresh();
        cb(m.hasMatch() ? m.captured(1) : QString(), QString());
    });
}

void DriveManager::unmount(const Drive &drive, bool powerOff, Callback cb)
{
    auto doPowerOff = [this, drive, cb, powerOff]() {
        if (!powerOff || drive.parentDevice.isEmpty()) {
            refresh();
            cb(QString(), QString());
            return;
        }
        runUdisks(this, {QStringLiteral("power-off"), QStringLiteral("-b"), drive.parentDevice},
                  [this, cb](bool, const QString &, const QString &) {
            // power-off nie zawsze jest obslugiwany - odmontowanie wystarczy
            refresh();
            cb(QString(), QString());
        });
    };

    if (!drive.machine.isEmpty()) {
        if (!drive.mounted || drive.device.isEmpty()) {
            cb(QString(), QString());
            return;
        }
        runTool(this, QStringLiteral("ssh"),
                Remote::sshArgs(drive.machine)
                    + QStringList{QStringLiteral("udisksctl unmount --no-user-interaction -b ")
                                  + Remote::shellQuote(drive.device)},
                [this, cb](bool ok, const QString &out, const QString &err) {
            refresh();
            cb(QString(), ok ? QString() : (err.isEmpty() ? out : err));
        });
        return;
    }
    if (!drive.mounted) {
        doPowerOff();
        return;
    }
    if (drive.device.isEmpty()) { // sshfs i inne montowania FUSE
        const QString mp = drive.mountPoint;
        runTool(this, QStringLiteral("fusermount3"), {QStringLiteral("-u"), mp},
                [this, cb, mp](bool ok, const QString &out, const QString &err) {
            if (!ok) {
                cb(QString(), err.isEmpty() ? out : err);
                return;
            }
            if (mp.contains(QLatin1String("/totaler-ssh/")))
                QDir().rmdir(mp); // pusty katalog po naszym polaczeniu
            refresh();
            cb(QString(), QString());
        });
        return;
    }
    runUdisks(this, {QStringLiteral("unmount"), QStringLiteral("-b"), drive.device},
              [cb, doPowerOff](bool ok, const QString &out, const QString &err) {
        if (!ok) {
            cb(QString(), err.isEmpty() ? out : err);
            return;
        }
        doPowerOff();
    });
}
