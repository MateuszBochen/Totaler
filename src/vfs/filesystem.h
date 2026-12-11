#pragma once

#include <QDateTime>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>
#include <memory>

class Progress;

namespace Vfs {

// Jeden wpis katalogu.
struct Entry
{
    QString name;
    bool dir = false;
    bool link = false;
    qint64 size = 0;
    QDateTime mtime;
    QFileInfo info; // tylko gdy system plikow jest widoczny lokalnie (isMounted) - ikony
};

// Program z argumentami do uruchomienia na tym komputerze (ssh ..., docker exec ...).
struct Command
{
    QString program; // pusty = lokalna powloka w katalogu workDir (terminal)
    QStringList args;
    QString workDir;
};

// Miejsce z plikami: ten komputer, maszyna zdalna, kontener Dockera...
//
// Panele trzymaja sciezki jako tekst ("/home/x", punkt montowania sshfs, "docker://klucz:kontener/x").
// Vfs::fsFor(sciezka) zwraca system plikow, do ktorego nalezy sciezka; wszystkie metody
// przyjmuja i zwracaja takie sciezki panelu. nativePath() to sciezka "w srodku" (np. /var/www
// na maszynie zdalnej albo w kontenerze), uzywana w poleceniach powloki.
//
// Nowy rodzaj miejsca = nowa klasa + Vfs::registerProvider(). Operacje miedzy dwoma
// roznymi systemami plikow robia adaptery Transfer (transfer.h).
class FileSystem
{
public:
    enum class Kind { Local, Remote, Docker, Archive, Other };

    virtual ~FileSystem() = default;

    virtual Kind kind() const = 0;
    // Jednoznaczny identyfikator ("local", "ssh:klucz", "docker:klucz:kontener").
    // Ten sam id = ten sam system plikow (operacje w jego obrebie: copyWithin/moveWithin).
    virtual QString id() const = 0;
    // Maszyna, na ktorej leza pliki ("" = ten komputer).
    virtual QString hostKey() const = 0;
    // Opis do paska stanu ("kontener Docker: web na serwer"); pusty dla tego komputera.
    virtual QString title() const = 0;

    // --- Wlasciwosci ---
    // Sciezki panelu sa prawdziwymi sciezkami lokalnymi (QFile, QFileSystemWatcher, URL-e dla
    // innych programow). Prawda dla tego komputera i maszyn zdalnych (sshfs).
    virtual bool isMounted() const = 0;
    // Dostep przez siec: bez czytania zawartosci plikow (ikony), bez powiadomien o zmianach.
    virtual bool isNetwork() const = 0;
    virtual bool canTrash() const = 0;
    // Tylko do odczytu (np. archiwum): kopiowanie do niego, usuwanie, zmiana nazwy - odmowa.
    virtual bool isReadOnly() const { return false; }
    // Mozna uruchomic shellCommand() (find/grep w wyszukiwarce). Bez powloki wyszukiwarka
    // przeglada katalogi przez list().
    virtual bool hasShell() const { return true; }
    // Polaczenie nadal dziala (np. SSH).
    virtual bool alive() const { return true; }

    // --- Sciezki ---
    virtual QString clean(const QString &path) const = 0;
    virtual QString join(const QString &dir, const QString &name) const = 0;
    virtual QString parentOf(const QString &path) const = 0; // pusty dla katalogu glownego
    virtual QString fileName(const QString &path) const = 0;
    virtual QString displayPath(const QString &path) const = 0;   // "serwer:/var/www"
    virtual QString copyablePath(const QString &path) const { return displayPath(path); } // "Kopiuj sciezke"
    virtual QString nativePath(const QString &path) const = 0;    // sciezka w poleceniach powloki
    virtual QString panelPath(const QString &native) const = 0;   // odwrotnosc nativePath

    // --- Odczyt ---
    virtual bool list(const QString &dir, bool showHidden, QVector<Entry> *out, QString *error) const = 0;
    virtual bool exists(const QString &path) const = 0;
    virtual bool isDir(const QString &path) const = 0;
    // Rozmiar pliku/katalogu (rekurencyjnie); -1 = nieznany. fileCount - gdy da sie policzyc.
    virtual qint64 diskUsage(const QString &path, qint64 *fileCount = nullptr,
                             const std::atomic_bool *cancel = nullptr) const = 0;
    virtual qint64 freeSpace(const QString &path) const = 0; // -1 = nieznane
    // Plik do otwarcia lokalnym programem: ta sama sciezka albo pobrana kopia.
    virtual QString localFile(const QString &path, QString *error) const = 0;

    // --- Zmiany ---
    virtual bool makeDir(const QString &path, QString *error) = 0;   // z katalogami posrednimi
    virtual bool makeFile(const QString &path, QString *error) = 0;  // blad, gdy istnieje
    virtual bool rename(const QString &from, const QString &to, QString *error) = 0;
    virtual bool remove(const QString &path, QString *error) = 0;    // trwale, rekurencyjnie
    virtual bool trash(const QString &path, QString *error) = 0;
    // Katalog tymczasowy w tym systemie plikow (miejsce przeladunku przy transferach).
    virtual QString makeTempDir(QString *error) = 0;

    // Kopiowanie/przenoszenie w obrebie tego systemu plikow (dst - pelna sciezka docelowa;
    // istniejacy katalog docelowy jest laczony ze zrodlowym).
    virtual bool copyWithin(const QString &src, const QString &dst, Progress *progress, QString *error) = 0;
    virtual bool moveWithin(const QString &src, const QString &dst, Progress *progress, QString *error) = 0;

    // --- Powloka ---
    // Nieinteraktywne "sh -c script" tam, gdzie leza pliki (np. find/grep w wyszukiwarce).
    virtual Command shellCommand(const QString &script) const = 0;
    // Interaktywna powloka w katalogu (terminal). Pusty program = lokalna powloka w workDir.
    virtual Command terminalCommand(const QString &dir) const = 0;
};

using FsPtr = std::shared_ptr<FileSystem>;

}
