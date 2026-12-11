#pragma once

#include "filesystem.h"

namespace Vfs {

// Kontener Dockera na tym komputerze albo na maszynie zdalnej (docker przez jej polaczenie SSH).
// Sciezki: docker://kontener/x albo docker://klucz:kontener/x. Wszystko przez "docker exec".
class DockerFs : public FileSystem
{
public:
    static FsPtr forRef(const QString &ref);   // "kontener" albo "klucz:kontener"
    static FsPtr forPath(const QString &path); // provider

    explicit DockerFs(const QString &ref);

    QString ref() const { return m_ref; }
    QString container() const { return m_name; }
    // Argument dla "docker cp" na maszynie kontenera ("kontener:/sciezka")
    QString cpArg(const QString &path) const;
    bool exec(const QStringList &cmd, QString *error = nullptr, QByteArray *out = nullptr,
              Progress *progress = nullptr) const;

    Kind kind() const override { return Kind::Docker; }
    QString id() const override { return QStringLiteral("docker:") + m_ref; }
    QString hostKey() const override { return m_key; }
    QString title() const override;
    bool isMounted() const override { return false; }
    bool isNetwork() const override { return true; }
    bool canTrash() const override { return false; }
    bool alive() const override;

    QString clean(const QString &path) const override;
    QString join(const QString &dir, const QString &name) const override;
    QString parentOf(const QString &path) const override;
    QString fileName(const QString &path) const override;
    QString displayPath(const QString &path) const override;
    QString nativePath(const QString &path) const override;
    QString panelPath(const QString &native) const override;

    bool list(const QString &dir, bool showHidden, QVector<Entry> *out, QString *error) const override;
    bool exists(const QString &path) const override;
    bool isDir(const QString &path) const override;
    qint64 diskUsage(const QString &path, qint64 *fileCount, const std::atomic_bool *cancel) const override;
    qint64 freeSpace(const QString &) const override { return -1; }
    QString localFile(const QString &path, QString *error) const override;

    bool makeDir(const QString &path, QString *error) override;
    bool makeFile(const QString &path, QString *error) override;
    bool rename(const QString &from, const QString &to, QString *error) override;
    bool remove(const QString &path, QString *error) override;
    bool trash(const QString &path, QString *error) override;
    QString makeTempDir(QString *error) override;
    bool copyWithin(const QString &src, const QString &dst, Progress *progress, QString *error) override;
    bool moveWithin(const QString &src, const QString &dst, Progress *progress, QString *error) override;

    Command shellCommand(const QString &script) const override;
    Command terminalCommand(const QString &dir) const override;

private:
    // docker z argumentami: lokalnie albo przez ssh na maszynie kontenera
    Command dockerCommand(const QStringList &args, bool tty) const;

    QString m_ref;  // "klucz:kontener" albo "kontener"
    QString m_key;  // maszyna ("" = ten komputer)
    QString m_name; // nazwa kontenera
};

}
