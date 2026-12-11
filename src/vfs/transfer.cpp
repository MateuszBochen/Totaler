#include "transfer.h"
#include "adapters.h"
#include "progress.h"
#include "vfs.h"

#include <QMutex>

#include <vector>

namespace Vfs {

bool Transfer::move(FileSystem &srcFs, const QString &src, FileSystem &dstFs, const QString &dst,
                    Progress *progress, QString *error) const
{
    if (!copy(srcFs, src, dstFs, dst, progress, error))
        return false;
    if (srcFs.remove(src, error))
        return true;
    if (error && error->isEmpty())
        *error = QObject::tr("Skopiowano, ale nie udało się usunąć źródła: %1").arg(srcFs.displayPath(src));
    return false;
}

namespace Transfers {

namespace {

struct Registry
{
    QMutex mutex;
    std::vector<std::unique_ptr<Transfer>> list; // od najwyzszego priorytetu
};

void insertSorted(Registry &r, std::unique_ptr<Transfer> t)
{
    auto it = r.list.begin();
    while (it != r.list.end() && (*it)->priority() >= t->priority())
        ++it;
    r.list.insert(it, std::move(t));
}

Registry &registry()
{
    static Registry *r = []() {
        auto *reg = new Registry;
        for (auto &t : builtinTransfers())
            insertSorted(*reg, std::move(t));
        return reg;
    }();
    return *r;
}

bool run(bool move, const QString &src, const QString &dst, Progress *progress, QString *error)
{
    const FsPtr s = fsFor(src), d = fsFor(dst);
    if (d->isReadOnly() || (move && s->isReadOnly())) {
        if (error)
            *error = QObject::tr("%1 jest tylko do odczytu.")
                         .arg(d->isReadOnly() ? d->title() : s->title());
        return false;
    }
    const Transfer *t = find(*s, *d);
    if (!t) {
        if (error)
            *error = QObject::tr("Nie umiem przenieść danych z %1 do %2.").arg(s->displayPath(src), d->displayPath(dst));
        return false;
    }
    if (progress) {
        if (progress->isCanceled())
            return false;
        progress->setLabel(s->displayPath(src));
    }
    return move ? t->move(*s, src, *d, dst, progress, error) : t->copy(*s, src, *d, dst, progress, error);
}

}

void add(std::unique_ptr<Transfer> transfer)
{
    Registry &r = registry();
    QMutexLocker lock(&r.mutex);
    insertSorted(r, std::move(transfer));
}

const Transfer *find(const FileSystem &src, const FileSystem &dst)
{
    Registry &r = registry();
    QMutexLocker lock(&r.mutex);
    for (const auto &t : r.list)
        if (t->supports(src, dst))
            return t.get();
    return nullptr;
}

bool copy(const QString &src, const QString &dst, Progress *progress, QString *error)
{
    return run(false, src, dst, progress, error);
}

bool move(const QString &src, const QString &dst, Progress *progress, QString *error)
{
    return run(true, src, dst, progress, error);
}

}

}
