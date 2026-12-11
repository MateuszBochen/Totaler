#include "vfs.h"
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
