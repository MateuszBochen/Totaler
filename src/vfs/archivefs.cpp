#include "archivefs.h"
#include "progress.h"
#include "vfs.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSet>

#include <archive.h>
#include <archive_entry.h>

#include <memory>

namespace Vfs {

namespace {

using ArchivePtr = std::unique_ptr<struct archive, int (*)(struct archive *)>;

ArchivePtr openReader(const QString &file, QString *error)
{
    ArchivePtr a(archive_read_new(), archive_read_free);
    archive_read_support_filter_all(a.get());
    archive_read_support_format_all(a.get());
    if (archive_read_open_filename(a.get(), QFile::encodeName(file).constData(), 1 << 16) != ARCHIVE_OK) {
        if (error)
            *error = QObject::tr("Nie można otworzyć archiwum %1:\n%2")
                         .arg(QFileInfo(file).fileName(), QString::fromLocal8Bit(archive_error_string(a.get())));
        return ArchivePtr(nullptr, archive_read_free);
    }
    return a;
}

// Sciezka wpisu jako "/dir/plik"; pusta dla wpisow do pominiecia ("/", "..", "../x")
QString entryPath(struct archive_entry *e)
{
    const char *utf8 = archive_entry_pathname_utf8(e);
    const QString raw = utf8 ? QString::fromUtf8(utf8) : QFile::decodeName(archive_entry_pathname(e));
    const QString p = QDir::cleanPath(QStringLiteral("/") + raw);
    if (p == QLatin1String("/") || p.startsWith(QLatin1String("/..")))
        return QString();
    return p;
}

QString errorOf(struct archive *a)
{
    const char *msg = archive_error_string(a);
    return msg ? QString::fromLocal8Bit(msg) : QObject::tr("Błąd archiwum.");
}

QFileDevice::Permissions permissionsOf(mode_t mode)
{
    QFileDevice::Permissions p;
    if (mode & 0400) p |= QFileDevice::ReadOwner | QFileDevice::ReadUser;
    if (mode & 0200) p |= QFileDevice::WriteOwner | QFileDevice::WriteUser;
    if (mode & 0100) p |= QFileDevice::ExeOwner | QFileDevice::ExeUser;
    if (mode & 0040) p |= QFileDevice::ReadGroup;
    if (mode & 0020) p |= QFileDevice::WriteGroup;
    if (mode & 0010) p |= QFileDevice::ExeGroup;
    if (mode & 0004) p |= QFileDevice::ReadOther;
    if (mode & 0002) p |= QFileDevice::WriteOther;
    if (mode & 0001) p |= QFileDevice::ExeOther;
    return p;
}

// Czy ktorys katalog miedzy base a base+rel (bez ostatniego elementu) jest dowiazaniem -
// wtedy zapis moglby wyjsc poza katalog docelowy (zlosliwe archiwum).
bool crossesSymlink(const QString &base, const QString &rel)
{
    const QStringList parts = rel.split('/', Qt::SkipEmptyParts);
    QString p = base;
    for (int i = 0; i + 1 < parts.size(); ++i) {
        p += '/' + parts[i];
        if (QFileInfo(p).isSymLink())
            return true;
    }
    return false;
}

}

// ---------------------------------------------------------------------------

FsPtr ArchiveFs::forArchive(const QString &archive)
{
    static QMutex mutex;
    static QHash<QString, FsPtr> cache;
    QMutexLocker lock(&mutex);
    FsPtr &fs = cache[archive];
    if (!fs)
        fs = std::make_shared<ArchiveFs>(archive);
    return fs;
}

FsPtr ArchiveFs::forPath(const QString &path)
{
    QString outer;
    return parseArchive(path, &outer, nullptr) ? forArchive(outer) : nullptr;
}

ArchiveFs::ArchiveFs(const QString &archive)
    : m_archive(archive)
{
}

QString ArchiveFs::hostKey() const
{
    return fsFor(m_archive)->hostKey();
}

QString ArchiveFs::title() const
{
    return QObject::tr("archiwum %1").arg(QFileInfo(m_archive).fileName());
}

bool ArchiveFs::alive() const
{
    return fsFor(m_archive)->alive();
}

// --- Sciezki ---

QString ArchiveFs::clean(const QString &path) const
{
    return archivePath(m_archive, nativePath(path));
}

QString ArchiveFs::join(const QString &dir, const QString &name) const
{
    return archivePath(m_archive, nativePath(dir) + '/' + name);
}

QString ArchiveFs::parentOf(const QString &path) const
{
    const QString inner = nativePath(path);
    if (inner == QLatin1String("/"))
        return fsFor(m_archive)->parentOf(m_archive); // ".." z archiwum: katalog, w ktorym lezy
    return archivePath(m_archive, QFileInfo(inner).path());
}

QString ArchiveFs::fileName(const QString &path) const
{
    const QString inner = nativePath(path);
    if (inner == QLatin1String("/"))
        return fsFor(m_archive)->fileName(m_archive);
    return QFileInfo(inner).fileName();
}

QString ArchiveFs::displayPath(const QString &path) const
{
    const QString inner = nativePath(path);
    const QString outer = fsFor(m_archive)->displayPath(m_archive);
    return inner == QLatin1String("/") ? outer : outer + inner;
}

QString ArchiveFs::nativePath(const QString &path) const
{
    QString inner;
    return parseArchive(path, nullptr, &inner) ? inner : QDir::cleanPath(QStringLiteral("/") + path);
}

QString ArchiveFs::panelPath(const QString &native) const
{
    return archivePath(m_archive, native);
}

// --- Spis zawartosci ---

bool ArchiveFs::index(Index *out, QString *error) const
{
    QMutexLocker lock(&m_mutex);
    const QFileInfo fi(m_archive);
    if (m_index.size == fi.size() && m_index.mtime == fi.lastModified()) {
        *out = m_index;
        if (!m_index.error.isEmpty() && error)
            *error = m_index.error;
        return m_index.error.isEmpty();
    }

    Index idx;
    idx.size = fi.size();
    idx.mtime = fi.lastModified();
    QHash<QString, QSet<QString>> children;
    auto addParents = [&](const QString &path) {
        QString child = path;
        QString parent = QFileInfo(child).path();
        while (true) {
            children[parent].insert(QFileInfo(child).fileName());
            if (parent == QLatin1String("/"))
                break;
            if (!idx.entries.contains(parent)) { // katalog bez wlasnego wpisu (np. "a/b/c.txt")
                Entry d;
                d.name = QFileInfo(parent).fileName();
                d.dir = true;
                idx.entries.insert(parent, d);
            }
            child = parent;
            parent = QFileInfo(child).path();
        }
    };

    QString err;
    ArchivePtr a = openReader(m_archive, &err);
    if (a) {
        struct archive_entry *e = nullptr;
        while (true) {
            const int r = archive_read_next_header(a.get(), &e);
            if (r == ARCHIVE_EOF)
                break;
            if (r < ARCHIVE_WARN) {
                err = errorOf(a.get());
                break;
            }
            const QString path = entryPath(e);
            if (path.isEmpty())
                continue;
            Entry en;
            en.name = QFileInfo(path).fileName();
            const auto type = archive_entry_filetype(e);
            en.dir = type == AE_IFDIR;
            en.link = type == AE_IFLNK;
            en.size = en.dir ? 0 : archive_entry_size(e);
            if (archive_entry_mtime_is_set(e))
                en.mtime = QDateTime::fromSecsSinceEpoch(archive_entry_mtime(e));
            idx.entries.insert(path, en);
            addParents(path);
        }
    }
    for (auto it = children.cbegin(); it != children.cend(); ++it)
        idx.children.insert(it.key(), it.value().values());
    idx.error = err;
    m_index = idx;
    *out = idx;
    if (!err.isEmpty() && error)
        *error = err;
    return err.isEmpty();
}

// --- Odczyt ---

bool ArchiveFs::list(const QString &dir, bool showHidden, QVector<Entry> *out, QString *error) const
{
    Index idx;
    if (!index(&idx, error))
        return false;
    const QString inner = nativePath(dir);
    if (inner != QLatin1String("/") && !idx.entries.value(inner).dir) {
        if (error)
            *error = QObject::tr("Nie ma takiego katalogu w archiwum: %1").arg(inner);
        return false;
    }
    out->clear();
    const QString base = inner == QLatin1String("/") ? QString() : inner;
    for (const QString &name : idx.children.value(inner)) {
        if (!showHidden && name.startsWith('.'))
            continue;
        out->append(idx.entries.value(base + '/' + name));
    }
    return true;
}

bool ArchiveFs::exists(const QString &path) const
{
    const QString inner = nativePath(path);
    Index idx;
    return index(&idx, nullptr) && (inner == QLatin1String("/") || idx.entries.contains(inner));
}

bool ArchiveFs::isDir(const QString &path) const
{
    const QString inner = nativePath(path);
    Index idx;
    return index(&idx, nullptr) && (inner == QLatin1String("/") || idx.entries.value(inner).dir);
}

qint64 ArchiveFs::diskUsage(const QString &path, qint64 *fileCount, const std::atomic_bool *) const
{
    Index idx;
    if (!index(&idx, nullptr))
        return -1;
    const QString inner = nativePath(path);
    const QString prefix = inner == QLatin1String("/") ? QStringLiteral("/") : inner + '/';
    qint64 total = 0, count = 0;
    for (auto it = idx.entries.cbegin(); it != idx.entries.cend(); ++it) {
        if (it.value().dir || (it.key() != inner && !it.key().startsWith(prefix)))
            continue;
        total += it.value().size;
        ++count;
    }
    if (fileCount)
        *fileCount = count;
    return total;
}

QString ArchiveFs::localFile(const QString &path, QString *error) const
{
    // Kopia w katalogu tymczasowym (do otwarcia/podgladu); osobny katalog na archiwum
    const QString tag = QString::fromLatin1(
        QCryptographicHash::hash(m_archive.toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
    const QString local = QDir::tempPath() + QStringLiteral("/totaler-archive/") + tag + nativePath(path);
    if (!extract(nativePath(path), local, nullptr, error))
        return QString();
    return local;
}

bool ArchiveFs::extract(const QString &innerPath, const QString &dst, Progress *progress, QString *error) const
{
    const QString inner = QDir::cleanPath(QStringLiteral("/") + innerPath);
    const QString prefix = inner == QLatin1String("/") ? QString() : inner;
    ArchivePtr a = openReader(m_archive, error);
    if (!a)
        return false;
    if (isDir(archivePath(m_archive, inner)) && !QDir().mkpath(dst)) {
        if (error)
            *error = QObject::tr("Nie można utworzyć katalogu %1").arg(dst);
        return false;
    }
    QDir().mkpath(QFileInfo(dst).path());

    bool found = false;
    QStringList skipped;
    struct archive_entry *e = nullptr;
    while (true) {
        const int r = archive_read_next_header(a.get(), &e);
        if (r == ARCHIVE_EOF)
            break;
        if (r < ARCHIVE_WARN) {
            if (error)
                *error = errorOf(a.get());
            return false;
        }
        const QString path = entryPath(e);
        if (path.isEmpty() || !(prefix.isEmpty() || path == prefix || path.startsWith(prefix + '/')))
            continue;
        found = true;
        const QString rel = path.mid(prefix.size()); // "" dla samego elementu, "/x/y" dla zawartosci
        const QString out = dst + rel;
        if (progress) {
            if (progress->isCanceled()) {
                if (error)
                    *error = QObject::tr("Anulowano.");
                return false;
            }
            progress->setLabel(path);
        }
        if (crossesSymlink(dst, rel)) {
            skipped << path;
            continue;
        }
        const auto type = archive_entry_filetype(e);
        if (type == AE_IFDIR) {
            QDir().mkpath(out);
            continue;
        }
        QDir().mkpath(QFileInfo(out).path());
        const QFileInfo existing(out);
        if (existing.exists() || existing.isSymLink()) {
            if (existing.isDir() && !existing.isSymLink()) {
                skipped << path; // plik w miejscu katalogu - nie nadpisuj katalogu
                continue;
            }
            QFile::remove(out);
        }
        if (type == AE_IFLNK) {
            const char *target = archive_entry_symlink(e);
            if (!target || !QFile::link(QFile::decodeName(target), out))
                skipped << path;
            continue;
        }
        if (const char *hard = archive_entry_hardlink(e)) {
            // Twarde dowiazanie do wczesniejszego wpisu: kopia, jesli tamten zostal wypakowany
            const QString target = QDir::cleanPath(QStringLiteral("/") + QFile::decodeName(hard));
            if (!(prefix.isEmpty() || target.startsWith(prefix + '/'))
                || !QFile::copy(dst + target.mid(prefix.size()), out))
                skipped << path;
            continue;
        }
        if (type != AE_IFREG) {
            skipped << path; // urzadzenia, FIFO...
            continue;
        }
        QFile f(out);
        if (!f.open(QIODevice::WriteOnly)) {
            if (error)
                *error = QObject::tr("Nie można zapisać %1: %2").arg(out, f.errorString());
            return false;
        }
        const void *buf = nullptr;
        size_t size = 0;
        la_int64_t offset = 0;
        while (true) {
            const int rd = archive_read_data_block(a.get(), &buf, &size, &offset);
            if (rd == ARCHIVE_EOF)
                break;
            if (rd < ARCHIVE_WARN) { // np. zaszyfrowany wpis, uszkodzone dane
                const QString msg = errorOf(a.get());
                f.close();
                f.remove();
                if (error)
                    *error = QStringLiteral("%1: %2").arg(path, msg);
                return false;
            }
            if (f.pos() != offset)
                f.seek(offset); // pliki rzadkie
            if (f.write(static_cast<const char *>(buf), qint64(size)) != qint64(size)) {
                if (error)
                    *error = QObject::tr("Nie można zapisać %1: %2").arg(out, f.errorString());
                return false;
            }
            if (progress)
                progress->poll();
        }
        if (archive_entry_mtime_is_set(e))
            f.setFileTime(QDateTime::fromSecsSinceEpoch(archive_entry_mtime(e)), QFileDevice::FileModificationTime);
        f.close();
        const mode_t perm = archive_entry_perm(e);
        if (perm)
            QFile::setPermissions(out, permissionsOf(perm) | QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
    if (!found) {
        if (error)
            *error = QObject::tr("Nie ma w archiwum: %1").arg(inner);
        return false;
    }
    if (!skipped.isEmpty()) {
        if (error)
            *error = QObject::tr("Pominięto (dowiązania, pliki specjalne, konflikty): %1").arg(skipped.join(QStringLiteral(", ")));
        return false;
    }
    return true;
}

// --- Zmiany: archiwum tylko do odczytu ---

bool ArchiveFs::readOnlyError(QString *error) const
{
    if (error)
        *error = QObject::tr("%1 jest tylko do odczytu.").arg(title());
    return false;
}

bool ArchiveFs::makeDir(const QString &, QString *error) { return readOnlyError(error); }
bool ArchiveFs::makeFile(const QString &, QString *error) { return readOnlyError(error); }
bool ArchiveFs::rename(const QString &, const QString &, QString *error) { return readOnlyError(error); }
bool ArchiveFs::remove(const QString &, QString *error) { return readOnlyError(error); }
bool ArchiveFs::trash(const QString &, QString *error) { return readOnlyError(error); }
QString ArchiveFs::makeTempDir(QString *error) { readOnlyError(error); return QString(); }
bool ArchiveFs::copyWithin(const QString &, const QString &, Progress *, QString *error) { return readOnlyError(error); }
bool ArchiveFs::moveWithin(const QString &, const QString &, Progress *, QString *error) { return readOnlyError(error); }

// --- Powloka: brak; terminal - lokalna powloka w katalogu archiwum ---

Command ArchiveFs::shellCommand(const QString &) const
{
    return {};
}

Command ArchiveFs::terminalCommand(const QString &) const
{
    const FsPtr outer = fsFor(m_archive);
    return outer->terminalCommand(outer->parentOf(m_archive));
}

}
