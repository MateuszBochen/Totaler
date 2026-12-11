#pragma once

#include "localfs.h"

namespace Vfs {

// Maszyna zdalna: jej "/" zamontowany przez sshfs (odczyt i zwykle operacje na plikach),
// a operacje w obrebie maszyny (cp, mv, rm, du) jako polecenia przez polaczenie SSH -
// bez przesylania danych przez ten komputer.
class RemoteFs : public MountedFs
{
public:
    static FsPtr forKey(const QString &key);
    static FsPtr forPath(const QString &path); // provider

    explicit RemoteFs(const QString &key) : m_key(key) {}

    Kind kind() const override { return Kind::Remote; }
    QString id() const override { return QStringLiteral("ssh:") + m_key; }
    QString hostKey() const override { return m_key; }
    QString title() const override;
    bool isNetwork() const override { return true; }
    bool canTrash() const override { return true; } // gio trash na maszynie, jesli jest
    bool alive() const override;

    QString parentOf(const QString &path) const override;
    QString displayPath(const QString &path) const override;
    QString copyablePath(const QString &path) const override;
    QString nativePath(const QString &path) const override;
    QString panelPath(const QString &native) const override;

    qint64 diskUsage(const QString &path, qint64 *fileCount, const std::atomic_bool *cancel) const override;

    bool remove(const QString &path, QString *error) override;
    bool trash(const QString &path, QString *error) override;
    QString makeTempDir(QString *error) override;
    bool copyWithin(const QString &src, const QString &dst, Progress *progress, QString *error) override;
    bool moveWithin(const QString &src, const QString &dst, Progress *progress, QString *error) override;

    Command shellCommand(const QString &script) const override;
    Command terminalCommand(const QString &dir) const override;

private:
    QString m_key;
};

}
