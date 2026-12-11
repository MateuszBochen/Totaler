#include "localfs.h"
#include "../fileops.h"

#include <QDir>
#include <QFile>
#include <QStorageInfo>
#include <QTemporaryDir>

namespace Vfs {

// ---------------------------------------------------------------------------
// MountedFs
// ---------------------------------------------------------------------------

QString MountedFs::clean(const QString &path) const
{
    if (path.isEmpty())
        return path;
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

QString MountedFs::join(const QString &dir, const QString &name) const
{
    return QDir(dir).filePath(name);
}

QString MountedFs::parentOf(const QString &path) const
{
    QDir d(path);
    if (d.isRoot())
        return QString();
    return QFileInfo(QDir::cleanPath(path)).absolutePath();
}

QString MountedFs::fileName(const QString &path) const
{
    return QFileInfo(path).fileName();
}

bool MountedFs::list(const QString &dir, bool showHidden, QVector<Entry> *out, QString *error) const
{
    QDir d(dir);
    if (!d.exists() || !d.isReadable()) {
        if (error)
            *error = QObject::tr("Brak dostępu do katalogu %1").arg(displayPath(dir));
        return false;
    }
    QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System;
    if (showHidden)
        filters |= QDir::Hidden;
    const QFileInfoList list = d.entryInfoList(filters, QDir::NoSort);
    out->clear();
    out->reserve(list.size());
    for (const QFileInfo &fi : list) {
        Entry e;
        e.name = fi.fileName();
        e.dir = fi.isDir();
        e.link = fi.isSymLink();
        e.size = fi.isDir() ? 0 : fi.size();
        e.mtime = fi.lastModified();
        e.info = fi;
        out->append(e);
    }
    return true;
}

bool MountedFs::exists(const QString &path) const
{
    QFileInfo fi(path);
    return fi.exists() || fi.isSymLink();
}

bool MountedFs::isDir(const QString &path) const
{
    return QFileInfo(path).isDir();
}

qint64 MountedFs::freeSpace(const QString &path) const
{
    const QStorageInfo st(path); // sshfs podaje miejsce na dysku maszyny zdalnej
    return st.isValid() ? st.bytesAvailable() : -1;
}

QString MountedFs::localFile(const QString &path, QString *) const
{
    return path;
}

bool MountedFs::makeDir(const QString &path, QString *error)
{
    if (QDir().mkpath(path))
        return true;
    if (error)
        error->clear();
    return false;
}

bool MountedFs::makeFile(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

bool MountedFs::rename(const QString &from, const QString &to, QString *error)
{
    if (QDir().rename(from, to))
        return true;
    if (error)
        error->clear();
    return false;
}

// ---------------------------------------------------------------------------
// LocalFs
// ---------------------------------------------------------------------------

FsPtr LocalFs::instance()
{
    static const FsPtr fs = std::make_shared<LocalFs>();
    return fs;
}

qint64 LocalFs::diskUsage(const QString &path, qint64 *fileCount, const std::atomic_bool *cancel) const
{
    return FileOps::totalSize(path, fileCount, cancel);
}

bool LocalFs::remove(const QString &path, QString *)
{
    return FileOps::removePath(path);
}

bool LocalFs::trash(const QString &path, QString *)
{
    return QFile::moveToTrash(path); // np. pendrive bez kosza - false
}

QString LocalFs::makeTempDir(QString *error)
{
    QTemporaryDir dir(QDir::tempPath() + QStringLiteral("/totaler-XXXXXX"));
    if (!dir.isValid()) {
        if (error)
            *error = QObject::tr("Nie można utworzyć katalogu tymczasowego.");
        return QString();
    }
    dir.setAutoRemove(false); // sprzata wywolujacy: remove()
    return dir.path();
}

bool LocalFs::copyWithin(const QString &src, const QString &dst, Progress *progress, QString *error)
{
    if (FileOps::copyPath(src, dst, progress))
        return true;
    if (error && error->isEmpty())
        *error = QObject::tr("Kopiowanie nie powiodło się.");
    return false;
}

bool LocalFs::moveWithin(const QString &src, const QString &dst, Progress *progress, QString *error)
{
    if (FileOps::movePath(src, dst, progress))
        return true;
    if (error && error->isEmpty())
        *error = QObject::tr("Przenoszenie nie powiodło się.");
    return false;
}

Command LocalFs::shellCommand(const QString &script) const
{
    return {QStringLiteral("sh"), {QStringLiteral("-c"), script}};
}

Command LocalFs::terminalCommand(const QString &dir) const
{
    return {QString(), {}, dir}; // lokalna powloka w katalogu
}

}
