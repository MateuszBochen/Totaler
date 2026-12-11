#include "remotefs.h"
#include "progress.h"
#include "vfs.h"
#include "../remote.h"

#include <QDir>
#include <QHash>
#include <QMutex>

namespace Vfs {

FsPtr RemoteFs::forKey(const QString &key)
{
    static QMutex mutex;
    static QHash<QString, FsPtr> cache;
    QMutexLocker lock(&mutex);
    FsPtr &fs = cache[key];
    if (!fs)
        fs = std::make_shared<RemoteFs>(key);
    return fs;
}

FsPtr RemoteFs::forPath(const QString &path)
{
    if (isDocker(path) || isArchive(path))
        return nullptr;
    const QString key = Remote::keyOf(path);
    return key.isEmpty() ? nullptr : forKey(key);
}

QString RemoteFs::title() const
{
    Remote::Machine m;
    return Remote::machine(m_key, &m) ? m.title() : m_key;
}

bool RemoteFs::alive() const
{
    return Remote::alive(m_key);
}

QString RemoteFs::parentOf(const QString &path) const
{
    if (Remote::isMountRoot(path))
        return QString(); // "/" maszyny zdalnej
    return MountedFs::parentOf(path);
}

QString RemoteFs::displayPath(const QString &path) const
{
    return Remote::displayPath(path);
}

QString RemoteFs::copyablePath(const QString &path) const
{
    return Remote::scpPath(path);
}

QString RemoteFs::nativePath(const QString &path) const
{
    return Remote::remotePath(path);
}

QString RemoteFs::panelPath(const QString &native) const
{
    return Remote::localPath(m_key, native);
}

qint64 RemoteFs::diskUsage(const QString &path, qint64 *fileCount, const std::atomic_bool *) const
{
    if (fileCount)
        *fileCount = -1; // du nie liczy plikow
    QByteArray out;
    const QString q = Remote::shellQuote(nativePath(path));
    // GNU du: bajty; busybox: kilobajty
    if (!Remote::run(m_key, QStringLiteral("s=$(du -sb -- %1 2>/dev/null | cut -f1); "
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

bool RemoteFs::remove(const QString &path, QString *error)
{
    const QString r = nativePath(path);
    if (r == QLatin1String("/") || r.isEmpty()) {
        if (error)
            *error = QObject::tr("Odmowa usunięcia katalogu głównego maszyny zdalnej.");
        return false;
    }
    return Remote::run(m_key, QStringLiteral("rm -rf -- %1").arg(Remote::shellQuote(r)), nullptr, error, nullptr, 0);
}

bool RemoteFs::trash(const QString &path, QString *error)
{
    return Remote::run(m_key, QStringLiteral("gio trash -- %1").arg(Remote::shellQuote(nativePath(path))),
                       nullptr, error);
}

QString RemoteFs::makeTempDir(QString *error)
{
    QByteArray out;
    if (!Remote::run(m_key, QStringLiteral("mktemp -d /tmp/totaler-XXXXXX"), &out, error))
        return QString();
    const QString dir = QString::fromUtf8(out).trimmed();
    return dir.isEmpty() ? QString() : panelPath(dir);
}

bool RemoteFs::copyWithin(const QString &src, const QString &dst, Progress *progress, QString *error)
{
    const QString rs = nativePath(src), rd = nativePath(dst);
    // Istniejacy katalog docelowy: polacz zawartosc (jak przy kopiowaniu lokalnym)
    const bool merge = QFileInfo(src).isDir() && QFileInfo(dst).isDir();
    const QString cmd = QStringLiteral("cp -a -- %1 %2")
                            .arg(Remote::shellQuote(merge ? rs + QStringLiteral("/.") : rs), Remote::shellQuote(rd));
    return Remote::run(m_key, cmd, nullptr, error, progress, 0);
}

bool RemoteFs::moveWithin(const QString &src, const QString &dst, Progress *progress, QString *error)
{
    if (!exists(dst))
        return Remote::run(m_key, QStringLiteral("mv -- %1 %2")
                                      .arg(Remote::shellQuote(nativePath(src)), Remote::shellQuote(nativePath(dst))),
                           nullptr, error, progress, 0);
    return copyWithin(src, dst, progress, error) && remove(src, error);
}

Command RemoteFs::shellCommand(const QString &script) const
{
    return {QStringLiteral("ssh"), Remote::sshArgs(m_key) + QStringList{script}};
}

Command RemoteFs::terminalCommand(const QString &dir) const
{
    // Powloka na maszynie zdalnej, w katalogu panelu - przez istniejace polaczenie SSH
    return {QStringLiteral("ssh"),
            Remote::sshArgs(m_key, true)
                + QStringList{QStringLiteral("cd -- %1 2>/dev/null; exec \"${SHELL:-/bin/sh}\" -l")
                                  .arg(Remote::shellQuote(nativePath(dir)))}};
}

}
