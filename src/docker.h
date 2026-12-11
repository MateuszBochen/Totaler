#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

class Progress;

// Niskopoziomowe wywolania programu docker (lokalnie albo na maszynie zdalnej przez SSH).
// Operacje na plikach w kontenerach: Vfs::DockerFs (vfs/dockerfs.h).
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

// "docker <args>" na maszynie key ("" = ten komputer)
bool run(const QString &key, const QStringList &args, QByteArray *out = nullptr, QString *error = nullptr,
         Progress *progress = nullptr, int timeoutMs = 120000);
// container: "kontener" albo "klucz:kontener"
bool exec(const QString &container, const QStringList &cmd, QString *error = nullptr,
          QByteArray *out = nullptr, Progress *progress = nullptr);
bool list(const QString &container, const QString &inner, QList<Entry> *out, QString *error);

}
