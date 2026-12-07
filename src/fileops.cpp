#include "fileops.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProgressDialog>

namespace FileOps {

static bool exists(const QString &p)
{
    QFileInfo fi(p);
    return fi.exists() || fi.isSymLink();
}

bool removePath(const QString &path)
{
    QFileInfo fi(path);
    if (fi.isDir() && !fi.isSymLink())
        return QDir(path).removeRecursively();
    return QFile::remove(path);
}

bool copyPath(const QString &src, const QString &dst, QProgressDialog *progress)
{
    if (progress) {
        if (progress->wasCanceled())
            return false;
        progress->setLabelText(src);
        QApplication::processEvents();
    }

    QFileInfo fi(src);

    if (fi.isSymLink()) {
        if (exists(dst) && !removePath(dst))
            return false;
        return QFile::link(fi.symLinkTarget(), dst);
    }

    if (fi.isDir()) {
        if (!QDir().mkpath(dst))
            return false;
        const QFileInfoList entries = QDir(src).entryInfoList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
        for (const QFileInfo &e : entries)
            if (!copyPath(e.absoluteFilePath(), QDir(dst).filePath(e.fileName()), progress))
                return false;
        return true;
    }

    if (exists(dst) && !removePath(dst))
        return false;
    if (!QFile::copy(src, dst))
        return false;
    QFile::setPermissions(dst, QFile::permissions(src));
    return true;
}

bool movePath(const QString &src, const QString &dst, QProgressDialog *progress)
{
    QFileInfo s(src), d(dst);
    const bool mergeDirs = s.isDir() && !s.isSymLink() && d.isDir() && !d.isSymLink();

    if (!mergeDirs) {
        if (exists(dst) && !removePath(dst))
            return false;
        if (QDir().rename(src, dst))
            return true;
    }
    // Inny system plikow albo laczenie katalogow.
    if (!copyPath(src, dst, progress))
        return false;
    return removePath(src);
}

qint64 totalSize(const QString &path, qint64 *fileCount, const std::atomic_bool *cancel)
{
    QFileInfo fi(path);
    qint64 total = 0, count = 0;
    if (fi.isDir() && !fi.isSymLink()) {
        QDirIterator it(path, QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            if (cancel && *cancel)
                return -1;
            it.next();
            const QFileInfo f = it.fileInfo();
            if (f.isSymLink())
                continue;
            total += f.size();
            ++count;
        }
    } else {
        total = fi.isSymLink() ? 0 : fi.size();
        count = 1;
    }
    if (fileCount)
        *fileCount = count;
    return total;
}

QString uniqueCopyName(const QString &path)
{
    const QFileInfo fi(path);
    const QString name = fi.fileName();
    QString ext;
    const int dot = name.lastIndexOf('.');
    if (!fi.isDir() && dot > 0)
        ext = name.mid(dot);
    const QString base = name.left(name.size() - ext.size());
    for (int n = 1;; ++n) {
        const QString suffix = n == 1 ? QStringLiteral(" (kopia)") : QStringLiteral(" (kopia %1)").arg(n);
        const QString candidate = fi.dir().filePath(base + suffix + ext);
        if (!exists(candidate))
            return candidate;
    }
}

}
