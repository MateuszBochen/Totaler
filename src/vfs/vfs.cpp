#include "vfs.h"
#include "archivefs.h"
#include "dockerfs.h"
#include "localfs.h"
#include "remotefs.h"
#include "../remote.h"

#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QMutex>
#include <QUrl>

#include <map>

namespace Vfs {

namespace {

struct Registry
{
    QMutex mutex;
    std::multimap<int, Provider, std::greater<int>> providers;
};

Registry &registry()
{
    static Registry *r = []() {
        auto *reg = new Registry;
        reg->providers.emplace(100, &DockerFs::forPath);
        reg->providers.emplace(90, &ArchiveFs::forPath);
        reg->providers.emplace(50, &RemoteFs::forPath);
        return reg;
    }();
    return *r;
}

}

void registerProvider(int priority, Provider provider)
{
    Registry &r = registry();
    QMutexLocker lock(&r.mutex);
    r.providers.emplace(priority, std::move(provider));
}

FsPtr fsFor(const QString &path)
{
    Registry &r = registry();
    QMutexLocker lock(&r.mutex);
    for (const auto &p : r.providers)
        if (FsPtr fs = p.second(path))
            return fs;
    return LocalFs::instance();
}

FsPtr hostFs(const QString &key)
{
    return key.isEmpty() ? LocalFs::instance() : RemoteFs::forKey(key);
}

bool sameFs(const QString &a, const QString &b)
{
    return fsFor(a)->id() == fsFor(b)->id();
}

static const QString kScheme = QStringLiteral("docker://");

bool isDocker(const QString &path)
{
    return path.startsWith(kScheme);
}

bool parseDocker(const QString &path, QString *container, QString *inner)
{
    if (!isDocker(path))
        return false;
    const QString rest = path.mid(kScheme.size());
    const int slash = rest.indexOf('/');
    const QString c = slash < 0 ? rest : rest.left(slash);
    if (c.isEmpty())
        return false;
    if (container)
        *container = c;
    if (inner)
        *inner = QDir::cleanPath(QStringLiteral("/") + (slash < 0 ? QString() : rest.mid(slash)));
    return true;
}

QString dockerPath(const QString &container, const QString &inner)
{
    return kScheme + container + QDir::cleanPath(QStringLiteral("/") + inner);
}

static const QString kArchiveScheme = QStringLiteral("archive://");

bool isArchive(const QString &path)
{
    return path.startsWith(kArchiveScheme);
}

bool parseArchive(const QString &path, QString *archive, QString *inner)
{
    if (!isArchive(path))
        return false;
    // Sciezka archiwum jest oczyszczona (bez "//"), wiec pierwsze "//" oddziela wnetrze
    const QString rest = path.mid(kArchiveScheme.size());
    const int sep = rest.indexOf(QLatin1String("//"));
    const QString a = sep < 0 ? rest : rest.left(sep);
    if (a.isEmpty())
        return false;
    if (archive)
        *archive = a;
    if (inner)
        *inner = QDir::cleanPath(QStringLiteral("/") + (sep < 0 ? QString() : rest.mid(sep + 2)));
    return true;
}

QString archivePath(const QString &archive, const QString &inner)
{
    return kArchiveScheme + archive + QStringLiteral("//")
           + QDir::cleanPath(QStringLiteral("/") + inner).mid(1);
}

bool isArchiveName(const QString &fileName)
{
    static const QStringList suffixes = {
        QStringLiteral(".zip"), QStringLiteral(".rar"), QStringLiteral(".7z"), QStringLiteral(".tar"),
        QStringLiteral(".tar.gz"), QStringLiteral(".tgz"), QStringLiteral(".tar.bz2"), QStringLiteral(".tbz"),
        QStringLiteral(".tbz2"), QStringLiteral(".tar.xz"), QStringLiteral(".txz"), QStringLiteral(".tar.zst"),
        QStringLiteral(".tzst"), QStringLiteral(".tar.lz"), QStringLiteral(".tar.lzma"), QStringLiteral(".tar.Z"),
        QStringLiteral(".iso"), QStringLiteral(".cpio")};
    for (const QString &s : suffixes)
        if (fileName.endsWith(s, Qt::CaseInsensitive) && fileName.size() > s.size())
            return true;
    return false;
}

QString openArchive(const QString &file, QString *error)
{
    const FsPtr fs = fsFor(file);
    if (!isArchiveName(fs->fileName(file)))
        return QString();
    if (fs->isMounted())
        return archivePath(fs->clean(file), QStringLiteral("/"));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const QString local = fs->localFile(file, error); // kontener, archiwum w archiwum...
    QApplication::restoreOverrideCursor();
    return local.isEmpty() ? QString() : archivePath(local, QStringLiteral("/"));
}

QString resolveArchive(const QString &path)
{
    const FsPtr fs = fsFor(path);
    if (!fs->isMounted() || fs->exists(path))
        return path;
    for (QString p = fs->parentOf(path); !p.isEmpty(); p = fs->parentOf(p)) {
        const QFileInfo fi(p);
        if (fi.isFile() && isArchiveName(fi.fileName()))
            return archivePath(fs->clean(p), fs->clean(path).mid(fs->clean(p).size()));
        if (fi.exists())
            break;
    }
    return path;
}

QString shellPath(const QString &path)
{
    QString p = path;
    for (int guard = 0; guard < 256; ++guard) {
        const FsPtr fs = fsFor(p);
        if (fs->hasShell())
            return p;
        const QString up = fs->parentOf(p);
        if (up.isEmpty())
            break;
        p = up;
    }
    return QDir::homePath();
}

QString clean(const QString &path) { return fsFor(path)->clean(path); }
QString join(const QString &dir, const QString &name) { return fsFor(dir)->join(dir, name); }
QString parentOf(const QString &path) { return fsFor(path)->parentOf(path); }
QString fileName(const QString &path) { return fsFor(path)->fileName(path); }
QString displayPath(const QString &path) { return fsFor(path)->displayPath(path); }
bool isRoot(const QString &path) { return parentOf(path).isEmpty(); }
bool exists(const QString &path) { return fsFor(path)->exists(path); }
bool isDir(const QString &path) { return fsFor(path)->isDir(path); }

bool openFile(const QString &path, QString *error)
{
    const FsPtr fs = fsFor(path);
    QString local = path;
    if (!fs->isMounted()) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        local = fs->localFile(path, error);
        QApplication::restoreOverrideCursor();
        if (local.isEmpty())
            return false;
    }
    return QDesktopServices::openUrl(QUrl::fromLocalFile(local));
}

QString uniqueCopyName(const QString &path)
{
    const FsPtr fs = fsFor(path);
    const QString dir = fs->parentOf(path);
    const QString name = fs->fileName(path);
    QString ext;
    const int dot = name.lastIndexOf('.');
    if (dot > 0 && !fs->isDir(path))
        ext = name.mid(dot);
    const QString base = name.left(name.size() - ext.size());
    for (int n = 1;; ++n) {
        const QString suffix = n == 1 ? QStringLiteral(" (kopia)") : QStringLiteral(" (kopia %1)").arg(n);
        const QString candidate = fs->join(dir, base + suffix + ext);
        if (!fs->exists(candidate))
            return candidate;
    }
}

}
