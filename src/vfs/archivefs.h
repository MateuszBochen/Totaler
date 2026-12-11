#pragma once

#include "filesystem.h"

#include <QHash>
#include <QMutex>

namespace Vfs {

// Archiwum (zip, rar, 7z, tar.*, iso...) przegladane jak katalog, tylko do odczytu - przez libarchive.
// Sciezki: archive://<sciezka archiwum>//<sciezka w srodku>, np. archive:///home/x/a.zip//dir/plik.txt.
// Archiwum musi lezec w miejscu widocznym lokalnie (ten komputer, maszyna zdalna przez sshfs);
// archiwum w kontenerze albo w innym archiwum jest najpierw kopiowane do katalogu tymczasowego.
class ArchiveFs : public FileSystem
{
public:
    static FsPtr forArchive(const QString &archive);
    static FsPtr forPath(const QString &path); // provider

    explicit ArchiveFs(const QString &archive);

    QString archive() const { return m_archive; }

    // Wypakowuje plik/katalog z archiwum (inner) do dst - pelnej sciezki lokalnej.
    // Istniejacy katalog docelowy jest laczony, istniejace pliki nadpisywane.
    bool extract(const QString &inner, const QString &dst, Progress *progress, QString *error) const;

    Kind kind() const override { return Kind::Archive; }
    QString id() const override { return QStringLiteral("archive:") + m_archive; }
    QString hostKey() const override;
    QString title() const override;
    bool isMounted() const override { return false; }
    bool isNetwork() const override { return false; }
    bool canTrash() const override { return false; }
    bool isReadOnly() const override { return true; }
    bool hasShell() const override { return false; }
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
    struct Index
    {
        QDateTime mtime;
        qint64 size = -1;
        QHash<QString, Entry> entries;          // "/dir/plik" -> wpis
        QHash<QString, QStringList> children;   // "/dir" -> nazwy w katalogu
        QString error;
    };
    // Spis zawartosci (wczytany raz, ponownie gdy archiwum sie zmienilo).
    bool index(Index *out, QString *error) const;
    bool readOnlyError(QString *error) const;

    QString m_archive; // sciezka panelu pliku archiwum (lokalna albo sshfs)
    mutable QMutex m_mutex;
    mutable Index m_index;
};

}
