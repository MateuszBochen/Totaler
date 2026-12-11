#pragma once

#include "filesystem.h"

namespace Vfs {

// Wspolna podstawa systemow plikow widocznych jako lokalne sciezki (QFile/QDir):
// ten komputer i maszyny zdalne zamontowane przez sshfs.
class MountedFs : public FileSystem
{
public:
    bool isMounted() const override { return true; }

    QString clean(const QString &path) const override;
    QString join(const QString &dir, const QString &name) const override;
    QString parentOf(const QString &path) const override;
    QString fileName(const QString &path) const override;

    bool list(const QString &dir, bool showHidden, QVector<Entry> *out, QString *error) const override;
    bool exists(const QString &path) const override;
    bool isDir(const QString &path) const override;
    qint64 freeSpace(const QString &path) const override;
    QString localFile(const QString &path, QString *error) const override;

    bool makeDir(const QString &path, QString *error) override;
    bool makeFile(const QString &path, QString *error) override;
    bool rename(const QString &from, const QString &to, QString *error) override;
};

// Ten komputer.
class LocalFs : public MountedFs
{
public:
    static FsPtr instance();

    Kind kind() const override { return Kind::Local; }
    QString id() const override { return QStringLiteral("local"); }
    QString hostKey() const override { return QString(); }
    QString title() const override { return QString(); }
    bool isNetwork() const override { return false; }
    bool canTrash() const override { return true; }

    QString displayPath(const QString &path) const override { return path; }
    QString nativePath(const QString &path) const override { return path; }
    QString panelPath(const QString &native) const override { return native; }

    qint64 diskUsage(const QString &path, qint64 *fileCount, const std::atomic_bool *cancel) const override;

    bool remove(const QString &path, QString *error) override;
    bool trash(const QString &path, QString *error) override;
    QString makeTempDir(QString *error) override;
    bool copyWithin(const QString &src, const QString &dst, Progress *progress, QString *error) override;
    bool moveWithin(const QString &src, const QString &dst, Progress *progress, QString *error) override;

    Command shellCommand(const QString &script) const override;
    Command terminalCommand(const QString &dir) const override;
};

}
