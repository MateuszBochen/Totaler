#pragma once

#include "filesystem.h"

#include <functional>

// Rejestr systemow plikow i funkcje pomocnicze dla sciezek panelu dowolnego rodzaju.
namespace Vfs {

// Dostawca: zwraca system plikow dla sciezki albo nullptr, gdy sciezka nie jest jego.
// Dostawcy sa pytani od najwyzszego priorytetu; ten komputer (LocalFs) to ostatnia deska ratunku.
using Provider = std::function<FsPtr(const QString &path)>;
void registerProvider(int priority, Provider provider);

FsPtr fsFor(const QString &path);
// System plikow calej maszyny ("" = ten komputer) - tam laduja dane miedzy kontenerami itp.
FsPtr hostFs(const QString &key);
bool sameFs(const QString &a, const QString &b);

// Skladnia sciezek kontenerow: docker://kontener/x albo docker://klucz:kontener/x (maszyna zdalna)
bool isDocker(const QString &path);
bool parseDocker(const QString &path, QString *container, QString *inner);
QString dockerPath(const QString &container, const QString &inner);

// Skroty: fsFor(path)->...
QString clean(const QString &path);
QString join(const QString &dir, const QString &name);
QString parentOf(const QString &path); // pusty dla katalogu glownego
QString fileName(const QString &path);
QString displayPath(const QString &path);
bool isRoot(const QString &path);
bool exists(const QString &path);
bool isDir(const QString &path);
// Otwiera plik domyslnym programem (z kontenera najpierw pobiera kopie).
bool openFile(const QString &path, QString *error = nullptr);
// "plik (kopia).txt", "plik (kopia 2).txt"... - pierwsza wolna nazwa
QString uniqueCopyName(const QString &path);

}
