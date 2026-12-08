#pragma once

#include "sshconnect.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

class QProgressDialog;
class QWidget;

// Maszyny zdalne (SSH). Panel "jest" na zdalnej maszynie: widzi jej pliki, dyski
// i kontenery Dockera, tak jakby Totaler dzialal tam.
//
// Jedno polaczenie SSH na maszyne (ControlMaster) - logowanie raz, a przez nie ida:
//  - pliki: caly "/" zdalnej maszyny zamontowany przez sshfs w
//    $XDG_RUNTIME_DIR/totaler-ssh/<klucz> (zwykle operacje na plikach dzialaja),
//  - polecenia (cp/mv/rm/du w obrebie maszyny, lsblk, docker, terminal).
//
// Sciezki zdalne w panelu to sciezki lokalne pod punktem montowania;
// displayPath() pokazuje je jako "nazwa:/sciezka".
namespace Remote {

struct Machine
{
    QString key;        // nazwa katalogu montowania, np. "user@host_22"
    SshSite site;
    QString mountPoint; // lokalny katalog z zamontowanym "/" maszyny
    QString home;       // katalog domowy na maszynie (np. /home/user)
    QString title() const { return site.title(); }
};

// --- Sciezki ---
QString keyOf(const QString &path);          // "" = lokalnie; dziala tez dla docker://klucz:kontener/...
bool isRemote(const QString &path);          // sciezka pod punktem montowania maszyny
bool isMountRoot(const QString &path);       // "/" zdalnej maszyny
QString remotePath(const QString &path);     // sciezka na maszynie ("/var/www")
QString localPath(const QString &key, const QString &remote); // odwrotnosc
QString displayPath(const QString &path);    // "serwer:/var/www" (dla lokalnych - bez zmian)
QString scpPath(const QString &path);        // "user@host:/var/www" (kopiuj sciezke)
// Tekst wpisany w pasek sciezki ("serwer:/x", "/x" na biezacej maszynie, "~/x") -> sciezka panelu.
QString fromInput(const QString &text, const QString &currentPath);

// --- Maszyny ---
QList<Machine> connected();                  // polaczone i zywe
bool machine(const QString &key, Machine *out);
bool isConnected(const SshSite &site);
bool alive(const QString &key);              // polaczenie SSH nadal dziala
QString homeOf(const QString &key);          // lokalna sciezka katalogu domowego na maszynie
QString keyFor(const SshSite &site);

using Callback = std::function<void(const QString &key, const QString &error)>;
// Laczy sie (klucz, a gdy serwer go nie przyjmie - haslo w okienku Totalera).
// Anulowanie: key i error puste.
void connect(const SshSite &site, QWidget *parent, Callback cb);
void disconnect(const QString &key);
// Przy starcie: stare montowania (poprzednia wersja) i martwe polaczenia.
void cleanupStale();

// --- Polecenia na maszynie (przez istniejace polaczenie) ---
QString shellQuote(const QString &s);
QStringList sshArgs(const QString &key, bool tty = false); // argumenty ssh przed poleceniem
bool run(const QString &key, const QString &command, QByteArray *out = nullptr, QString *error = nullptr,
         QProgressDialog *progress = nullptr, int timeoutMs = 60000);

// Operacje na plikach w obrebie jednej maszyny - bez przesylania danych przez ten komputer.
bool copy(const QString &src, const QString &dst, QProgressDialog *progress, QString *error);
bool move(const QString &src, const QString &dst, QProgressDialog *progress, QString *error);
bool remove(const QString &path, QString *error);
bool trash(const QString &path, QString *error);   // gio trash na maszynie
qint64 diskUsage(const QString &path);             // -1 = nieznany
qint64 freeSpace(const QString &path);             // -1 = nieznany

// Tryb pomocnika SSH_ASKPASS ("totaler --askpass"): podaje haslo procesowi ssh.
int askpassMain(int argc, char *argv[]);

}
