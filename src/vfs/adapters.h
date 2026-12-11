#pragma once

#include "transfer.h"

#include <vector>

namespace Vfs {

// Ten sam system plikow: jego wlasne copyWithin/moveWithin
// (cp lokalnie, cp przez SSH na maszynie, cp -a w kontenerze).
class SameFsTransfer : public Transfer
{
public:
    QString name() const override { return QStringLiteral("same-fs"); }
    int priority() const override { return 100; }
    bool supports(const FileSystem &src, const FileSystem &dst) const override;
    bool copy(FileSystem &srcFs, const QString &src, FileSystem &dstFs, const QString &dst,
              Progress *progress, QString *error) const override;
    bool move(FileSystem &srcFs, const QString &src, FileSystem &dstFs, const QString &dst,
              Progress *progress, QString *error) const override;
};

// Host <-> kontener na tej samej maszynie: "docker cp" na niej.
class DockerCpTransfer : public Transfer
{
public:
    QString name() const override { return QStringLiteral("docker-cp"); }
    int priority() const override { return 50; }
    bool supports(const FileSystem &src, const FileSystem &dst) const override;
    bool copy(FileSystem &srcFs, const QString &src, FileSystem &dstFs, const QString &dst,
              Progress *progress, QString *error) const override;
};

// Archiwum -> miejsce widoczne lokalnie (ten komputer, sshfs): wypakowanie przez libarchive.
// Do kontenera itp. dociera przez StagedTransfer (wypakowanie do katalogu tymczasowego).
class ArchiveExtractTransfer : public Transfer
{
public:
    QString name() const override { return QStringLiteral("archive-extract"); }
    int priority() const override { return 50; }
    bool supports(const FileSystem &src, const FileSystem &dst) const override;
    bool copy(FileSystem &srcFs, const QString &src, FileSystem &dstFs, const QString &dst,
              Progress *progress, QString *error) const override;
};

// Oba widoczne jako lokalne sciezki (ten komputer, sshfs): zwykle kopiowanie plikow.
class MountedTransfer : public Transfer
{
public:
    QString name() const override { return QStringLiteral("mounted"); }
    int priority() const override { return 10; }
    bool supports(const FileSystem &src, const FileSystem &dst) const override;
    bool copy(FileSystem &srcFs, const QString &src, FileSystem &dstFs, const QString &dst,
              Progress *progress, QString *error) const override;
};

// Ostatnia deska ratunku: przez katalog tymczasowy na maszynie posredniej, a kazdy z dwoch
// odcinkow robi inny adapter. Np. lokalny -> kontener na serwerze: lokalny -> /tmp na serwerze
// (sshfs), potem docker cp na serwerze. Dwa kontenery na roznych maszynach - przez ten komputer.
class StagedTransfer : public Transfer
{
public:
    QString name() const override { return QStringLiteral("staged"); }
    int priority() const override { return 0; }
    bool supports(const FileSystem &src, const FileSystem &dst) const override;
    bool copy(FileSystem &srcFs, const QString &src, FileSystem &dstFs, const QString &dst,
              Progress *progress, QString *error) const override;
};

std::vector<std::unique_ptr<Transfer>> builtinTransfers();

}
