#include "adapters.h"
#include "archivefs.h"
#include "dockerfs.h"
#include "vfs.h"
#include "../docker.h"
#include "../fileops.h"

namespace Vfs {

std::vector<std::unique_ptr<Transfer>> builtinTransfers()
{
    std::vector<std::unique_ptr<Transfer>> v;
    v.push_back(std::make_unique<SameFsTransfer>());
    v.push_back(std::make_unique<DockerCpTransfer>());
    v.push_back(std::make_unique<ArchiveExtractTransfer>());
    v.push_back(std::make_unique<MountedTransfer>());
    v.push_back(std::make_unique<StagedTransfer>());
    return v;
}

// ---------------------------------------------------------------------------

bool SameFsTransfer::supports(const FileSystem &src, const FileSystem &dst) const
{
    return src.id() == dst.id();
}

bool SameFsTransfer::copy(FileSystem &srcFs, const QString &src, FileSystem &, const QString &dst,
                          Progress *progress, QString *error) const
{
    return srcFs.copyWithin(src, dst, progress, error);
}

bool SameFsTransfer::move(FileSystem &srcFs, const QString &src, FileSystem &, const QString &dst,
                          Progress *progress, QString *error) const
{
    return srcFs.moveWithin(src, dst, progress, error);
}

// ---------------------------------------------------------------------------

bool DockerCpTransfer::supports(const FileSystem &src, const FileSystem &dst) const
{
    const bool srcDocker = dynamic_cast<const DockerFs *>(&src) != nullptr;
    const bool dstDocker = dynamic_cast<const DockerFs *>(&dst) != nullptr;
    if (srcDocker == dstDocker || src.hostKey() != dst.hostKey())
        return false;
    // Druga strona to sama maszyna (jej pliki), na ktorej dziala kontener
    return srcDocker ? dst.isMounted() : src.isMounted();
}

bool DockerCpTransfer::copy(FileSystem &srcFs, const QString &src, FileSystem &dstFs, const QString &dst,
                            Progress *progress, QString *error) const
{
    const auto *sd = dynamic_cast<const DockerFs *>(&srcFs);
    const auto *dd = dynamic_cast<const DockerFs *>(&dstFs);
    QString from = sd ? sd->cpArg(src) : srcFs.nativePath(src);
    const QString to = dd ? dd->cpArg(dst) : dstFs.nativePath(dst);
    if (srcFs.isDir(src) && dstFs.isDir(dst))
        from += QStringLiteral("/."); // istniejacy katalog: polacz zawartosc
    return Docker::run(srcFs.hostKey(), {QStringLiteral("cp"), from, to}, nullptr, error, progress);
}

// ---------------------------------------------------------------------------

bool ArchiveExtractTransfer::supports(const FileSystem &src, const FileSystem &dst) const
{
    return dynamic_cast<const ArchiveFs *>(&src) != nullptr && dst.isMounted();
}

bool ArchiveExtractTransfer::copy(FileSystem &srcFs, const QString &src, FileSystem &, const QString &dst,
                                  Progress *progress, QString *error) const
{
    const auto &archive = static_cast<const ArchiveFs &>(srcFs);
    return archive.extract(archive.nativePath(src), dst, progress, error);
}

// ---------------------------------------------------------------------------

bool MountedTransfer::supports(const FileSystem &src, const FileSystem &dst) const
{
    return src.isMounted() && dst.isMounted();
}

bool MountedTransfer::copy(FileSystem &, const QString &src, FileSystem &, const QString &dst,
                           Progress *progress, QString *error) const
{
    if (FileOps::copyPath(src, dst, progress))
        return true;
    if (error && error->isEmpty())
        *error = QObject::tr("Kopiowanie nie powiodło się.");
    return false;
}

// ---------------------------------------------------------------------------

bool StagedTransfer::supports(const FileSystem &src, const FileSystem &dst) const
{
    return !(src.isMounted() && dst.isMounted());
}

bool StagedTransfer::copy(FileSystem &srcFs, const QString &src, FileSystem &dstFs, const QString &dst,
                          Progress *progress, QString *error) const
{
    // Zabezpieczenie przed petla, gdy zaden adapter nie obsluguje odcinka do/z maszyny posredniej
    thread_local int depth = 0;
    if (depth >= 4) {
        if (error)
            *error = QObject::tr("Brak sposobu przesłania danych z %1 do %2.")
                         .arg(srcFs.displayPath(src), dstFs.displayPath(dst));
        return false;
    }

    // Gdzie przeladowac: na maszynie strony, ktorej nie widac lokalnie; dwie takie strony na
    // roznych maszynach - na tym komputerze.
    QString key;
    if (!srcFs.isMounted() && !dstFs.isMounted())
        key = srcFs.hostKey() == dstFs.hostKey() ? srcFs.hostKey() : QString();
    else if (!dstFs.isMounted())
        key = dstFs.hostKey();
    else
        key = srcFs.hostKey();

    const FsPtr host = hostFs(key);
    const QString tmp = host->makeTempDir(error);
    if (tmp.isEmpty())
        return false;
    const QString mid = host->join(tmp, srcFs.fileName(src));
    ++depth;
    const bool ok = Transfers::copy(src, mid, progress, error) && Transfers::copy(mid, dst, progress, error);
    --depth;
    host->remove(tmp, nullptr);
    return ok;
}

}
