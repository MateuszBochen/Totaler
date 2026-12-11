#include "dockerfs.h"
#include "transfer.h"
#include "vfs.h"
#include "../docker.h"
#include "../remote.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QMutex>
#include <QStandardPaths>

namespace Vfs {

FsPtr DockerFs::forRef(const QString &ref)
{
    static QMutex mutex;
    static QHash<QString, FsPtr> cache;
    QMutexLocker lock(&mutex);
    FsPtr &fs = cache[ref];
    if (!fs)
        fs = std::make_shared<DockerFs>(ref);
    return fs;
}

FsPtr DockerFs::forPath(const QString &path)
{
    QString ref;
    return parseDocker(path, &ref, nullptr) ? forRef(ref) : nullptr;
}

DockerFs::DockerFs(const QString &ref)
    : m_ref(ref)
{
    const int colon = ref.indexOf(':');
    m_key = colon > 0 ? ref.left(colon) : QString();
    m_name = colon > 0 ? ref.mid(colon + 1) : ref;
}

QString DockerFs::cpArg(const QString &path) const
{
    return m_name + ':' + nativePath(path);
}

bool DockerFs::exec(const QStringList &cmd, QString *error, QByteArray *out, Progress *progress) const
{
    return Docker::exec(m_ref, cmd, error, out, progress);
}

QString DockerFs::title() const
{
    QString t = QObject::tr("kontener Docker: %1").arg(m_name);
    Remote::Machine m;
    if (Remote::machine(m_key, &m))
        t += QObject::tr(" na %1").arg(m.title());
    return t;
}

bool DockerFs::alive() const
{
    return m_key.isEmpty() || Remote::alive(m_key);
}

// --- Sciezki ---

QString DockerFs::clean(const QString &path) const
{
    return dockerPath(m_ref, nativePath(path));
}

QString DockerFs::join(const QString &dir, const QString &name) const
{
    return dockerPath(m_ref, nativePath(dir) + '/' + name);
}

QString DockerFs::parentOf(const QString &path) const
{
    const QString i = nativePath(path);
    return i == QLatin1String("/") ? QString() : dockerPath(m_ref, QFileInfo(i).path());
}

QString DockerFs::fileName(const QString &path) const
{
    return QFileInfo(nativePath(path)).fileName();
}

QString DockerFs::displayPath(const QString &path) const
{
    // docker://klucz:kontener/x -> docker://kontener/x (maszyne pokazuje pasek dyskow)
    return dockerPath(m_name, nativePath(path));
}

QString DockerFs::nativePath(const QString &path) const
{
    QString inner;
    return parseDocker(path, nullptr, &inner) ? inner : QDir::cleanPath(QStringLiteral("/") + path);
}

QString DockerFs::panelPath(const QString &native) const
{
    return dockerPath(m_ref, native);
}

// --- Odczyt ---

bool DockerFs::list(const QString &dir, bool showHidden, QVector<Entry> *out, QString *error) const
{
    QList<Docker::Entry> list;
    if (!Docker::list(m_ref, nativePath(dir), &list, error))
        return false;
    out->clear();
    for (const Docker::Entry &d : list) {
        if (!showHidden && d.name.startsWith('.'))
            continue;
        Entry e;
        e.name = d.name;
        e.dir = d.dir;
        e.link = d.link;
        e.size = d.size;
        e.mtime = d.mtime;
        out->append(e);
    }
    return true;
}

bool DockerFs::exists(const QString &path) const
{
    const QString i = nativePath(path);
    return exec({QStringLiteral("test"), QStringLiteral("-e"), i})
        || exec({QStringLiteral("test"), QStringLiteral("-L"), i});
}

bool DockerFs::isDir(const QString &path) const
{
    return exec({QStringLiteral("test"), QStringLiteral("-d"), nativePath(path)});
}

qint64 DockerFs::diskUsage(const QString &path, qint64 *fileCount, const std::atomic_bool *) const
{
    if (fileCount)
        *fileCount = -1;
    QByteArray out;
    if (!exec({QStringLiteral("du"), QStringLiteral("-sk"), QStringLiteral("--"), nativePath(path)}, nullptr, &out))
        return -1;
    return out.split('\t').value(0).trimmed().toLongLong() * 1024;
}

QString DockerFs::localFile(const QString &path, QString *error) const
{
    // Kopia w katalogu tymczasowym (do otwarcia/podgladu)
    const QString inner = nativePath(path);
    const QString dir = QDir::tempPath() + QStringLiteral("/totaler-docker/") + m_name + QFileInfo(inner).path();
    QDir().mkpath(dir);
    const QString local = dir + '/' + QFileInfo(inner).fileName();
    if (QFileInfo::exists(local))
        QFile::remove(local);
    if (!Transfers::copy(path, local, nullptr, error))
        return QString();
    return local;
}

// --- Zmiany ---

bool DockerFs::makeDir(const QString &path, QString *error)
{
    return exec({QStringLiteral("mkdir"), QStringLiteral("-p"), QStringLiteral("--"), nativePath(path)}, error);
}

bool DockerFs::makeFile(const QString &path, QString *error)
{
    if (exists(path)) {
        if (error)
            *error = QObject::tr("Plik już istnieje.");
        return false;
    }
    return exec({QStringLiteral("touch"), QStringLiteral("--"), nativePath(path)}, error);
}

bool DockerFs::rename(const QString &from, const QString &to, QString *error)
{
    return exec({QStringLiteral("mv"), QStringLiteral("--"), nativePath(from), nativePath(to)}, error);
}

bool DockerFs::remove(const QString &path, QString *error)
{
    const QString i = nativePath(path);
    if (i == QLatin1String("/")) {
        if (error)
            *error = QObject::tr("Odmowa usunięcia katalogu głównego kontenera.");
        return false;
    }
    return exec({QStringLiteral("rm"), QStringLiteral("-rf"), QStringLiteral("--"), i}, error);
}

bool DockerFs::trash(const QString &, QString *error)
{
    if (error)
        *error = QObject::tr("W kontenerze nie ma kosza.");
    return false;
}

QString DockerFs::makeTempDir(QString *error)
{
    QByteArray out;
    if (!exec({QStringLiteral("mktemp"), QStringLiteral("-d"), QStringLiteral("/tmp/totaler-XXXXXX")}, error, &out))
        return QString();
    const QString dir = QString::fromUtf8(out).trimmed();
    return dir.isEmpty() ? QString() : panelPath(dir);
}

bool DockerFs::copyWithin(const QString &src, const QString &dst, Progress *progress, QString *error)
{
    // cp -a w srodku kontenera; istniejacy katalog docelowy - polacz zawartosc
    const QString from = isDir(dst) && isDir(src) ? nativePath(src) + QStringLiteral("/.") : nativePath(src);
    return exec({QStringLiteral("cp"), QStringLiteral("-a"), from, nativePath(dst)}, error, nullptr, progress);
}

bool DockerFs::moveWithin(const QString &src, const QString &dst, Progress *progress, QString *error)
{
    if (!exists(dst))
        return exec({QStringLiteral("mv"), QStringLiteral("--"), nativePath(src), nativePath(dst)}, error, nullptr,
                    progress);
    return copyWithin(src, dst, progress, error) && remove(src, error);
}

// --- Powloka ---

Command DockerFs::dockerCommand(const QStringList &args, bool tty) const
{
    if (m_key.isEmpty())
        return {QStringLiteral("docker"), args};
    QStringList quoted;
    for (const QString &a : args)
        quoted << Remote::shellQuote(a);
    return {QStringLiteral("ssh"), Remote::sshArgs(m_key, tty) + QStringList{QStringLiteral("docker ") + quoted.join(' ')}};
}

Command DockerFs::shellCommand(const QString &script) const
{
    return dockerCommand({QStringLiteral("exec"), m_name, QStringLiteral("sh"), QStringLiteral("-c"), script}, false);
}

Command DockerFs::terminalCommand(const QString &dir) const
{
    // docker exec -it ustawia w kontenerze TERM=xterm - bez kolorowego promptu
    return dockerCommand({QStringLiteral("exec"), QStringLiteral("-it"), QStringLiteral("-e"), QStringLiteral("TERM=xterm-256color"),
                          QStringLiteral("-e"), QStringLiteral("COLORTERM=truecolor"), QStringLiteral("-w"), nativePath(dir), m_name,
                          QStringLiteral("sh"), QStringLiteral("-c"),
                          QStringLiteral("command -v bash >/dev/null && exec bash || exec sh")},
                         true);
}

}
