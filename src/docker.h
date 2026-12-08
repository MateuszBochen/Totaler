#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

class QProgressDialog;

// Sciezki w panelu: lokalne ("/home/x") albo w kontenerze ("docker://nazwa/etc/nginx").
// Funkcje Vfs dzialaja dla obu rodzajow.
namespace Vfs {

bool isDocker(const QString &path);
bool parseDocker(const QString &path, QString *container, QString *inner);
QString dockerPath(const QString &container, const QString &inner);

QString clean(const QString &path);
QString join(const QString &dir, const QString &name);
QString parentOf(const QString &path); // pusty dla katalogu glownego
QString fileName(const QString &path);
bool isRoot(const QString &path);
bool exists(const QString &path);
bool isDir(const QString &path);
bool sameContainer(const QString &a, const QString &b);
// Otwiera plik domyslnym programem (z kontenera najpierw pobiera kopie).
bool openFile(const QString &path, QString *error = nullptr);

}

namespace Docker {

struct Container
{
    QString id;
    QString name;
    QString image;
    QString status;
};

struct Entry
{
    QString name;
    bool dir = false;
    bool link = false;
    qint64 size = 0;
    QDateTime mtime;
};

bool available();
// key: maszyna zdalna ("" = ten komputer). Sciezki kontenerow na maszynie: docker://klucz:kontener/...
QList<Container> running(bool *ok = nullptr, const QString &key = QString());

bool list(const QString &container, const QString &inner, QList<Entry> *out, QString *error);
bool exec(const QString &container, const QStringList &cmd, QString *error = nullptr,
          QByteArray *out = nullptr, QProgressDialog *progress = nullptr);

// Kopiowanie/przenoszenie miedzy dowolnymi sciezkami (lokalna <-> kontener, kontener <-> kontener).
// dst to pelna sciezka docelowa. Istniejacy katalog docelowy jest laczony z zrodlowym.
bool copy(const QString &src, const QString &dst, QProgressDialog *progress, QString *error);
bool move(const QString &src, const QString &dst, QProgressDialog *progress, QString *error);
bool remove(const QString &path, QString *error);
bool makeDir(const QString &path, QString *error);
bool makeFile(const QString &path, QString *error);
bool rename(const QString &from, const QString &to, QString *error);
qint64 diskUsage(const QString &path); // -1 = nieznany

// Pobiera plik z kontenera do katalogu tymczasowego (do otwarcia/podgladu).
QString fetchToTemp(const QString &path, QString *error);
bool openTerminal(const QString &path);

}
