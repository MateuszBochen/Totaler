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

// Skladnia sciezek archiwow: archive://<sciezka archiwum>//<sciezka w srodku>
bool isArchive(const QString &path);
bool parseArchive(const QString &path, QString *archive, QString *inner);
QString archivePath(const QString &archive, const QString &inner);
// Nazwa pliku wyglada na archiwum, ktore da sie otworzyc jak katalog (zip, rar, 7z, tar.*...)
bool isArchiveName(const QString &fileName);
// Sciezka korzenia archiwum dla pliku (Enter na archiwum). Archiwum spoza lokalnie widocznych
// miejsc (kontener, inne archiwum) jest najpierw kopiowane do katalogu tymczasowego.
// Pusta, gdy to nie archiwum albo blad (error).
QString openArchive(const QString &file, QString *error = nullptr);
// Wpisana sciezka typu "/x/a.zip/dir" (tak pokazuje ja panel) -> archive:///x/a.zip//dir
QString resolveArchive(const QString &path);
// Najblizszy katalog, w ktorym da sie uruchomic powloke (dla archiwum: katalog archiwum)
QString shellPath(const QString &path);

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
