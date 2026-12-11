#pragma once

#include "filesystem.h"

class Progress;

namespace Vfs {

// Adapter przenoszenia danych miedzy dwoma systemami plikow (panelami).
// Transfers::find() wybiera najbardziej wyspecjalizowany adapter (najwyzszy priorytet),
// ktory obsluguje pare (zrodlo, cel). Nowy sposob przesylania = nowa klasa + Transfers::add().
class Transfer
{
public:
    virtual ~Transfer() = default;

    virtual QString name() const = 0;
    virtual int priority() const = 0;
    virtual bool supports(const FileSystem &src, const FileSystem &dst) const = 0;
    // dst - pelna sciezka docelowa; istniejacy katalog docelowy jest laczony ze zrodlowym.
    virtual bool copy(FileSystem &srcFs, const QString &src, FileSystem &dstFs, const QString &dst,
                      Progress *progress, QString *error) const = 0;
    // Domyslnie: kopiuj, potem usun zrodlo.
    virtual bool move(FileSystem &srcFs, const QString &src, FileSystem &dstFs, const QString &dst,
                      Progress *progress, QString *error) const;
};

namespace Transfers {

void add(std::unique_ptr<Transfer> transfer);
const Transfer *find(const FileSystem &src, const FileSystem &dst);

// Kopiowanie/przenoszenie miedzy dowolnymi sciezkami panelu - wybiera adapter.
bool copy(const QString &src, const QString &dst, Progress *progress, QString *error);
bool move(const QString &src, const QString &dst, Progress *progress, QString *error);

}

}
