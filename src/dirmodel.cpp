#include "dirmodel.h"
#include "remote.h"
#include "docker.h"

#include <QDateTime>
#include <QDir>
#include <QLocale>
#include <QMimeData>
#include <QSet>
#include <QUrl>

#include <algorithm>

DirModel::DirModel(QObject *parent)
    : QAbstractTableModel(parent)
{
    m_collator.setNumericMode(true);
    m_collator.setCaseSensitivity(Qt::CaseInsensitive);

    m_debounce.setSingleShot(true);
    m_debounce.setInterval(150);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_debounce, qOverload<>(&QTimer::start));
    connect(&m_debounce, &QTimer::timeout, this, &DirModel::directoryChanged);

    m_spinner.setInterval(90);
    connect(&m_spinner, &QTimer::timeout, this, [this]() {
        ++m_spinFrame;
        for (const QString &name : qAsConst(m_pending)) {
            const int r = rowOf(name);
            if (r >= 0)
                emit dataChanged(index(r, Size), index(r, Size), {Qt::DisplayRole});
        }
    });
}

void DirModel::setSizePending(const QString &name, bool pending)
{
    if (pending)
        m_pending.insert(name);
    else
        m_pending.remove(name);
    if (m_pending.isEmpty())
        m_spinner.stop();
    else if (!m_spinner.isActive())
        m_spinner.start();
    const int r = rowOf(name);
    if (r >= 0)
        emit dataChanged(index(r, Size), index(r, Size));
}

void DirModel::setDirSizeByName(const QString &name, qint64 size)
{
    m_pending.remove(name);
    if (m_pending.isEmpty())
        m_spinner.stop();
    if (size >= 0)
        m_dirSizes.insert(name, size);
    const int r = rowOf(name);
    if (r >= 0)
        emit dataChanged(index(r, Size), index(r, Size));
}

bool DirModel::setPath(const QString &path, QString *error)
{
    const bool remote = Vfs::isDocker(path);
    QString clean = Vfs::clean(path);
    if (!remote) {
        QDir dir(path);
        if (!dir.exists() || !dir.isReadable()) {
            if (error)
                *error = tr("Brak dostępu do katalogu %1").arg(path);
            return false;
        }
        clean = QDir::cleanPath(dir.absolutePath());
    }

    // Najpierw wczytaj do bufora - przy bledzie (np. kontener zatrzymany) panel zostaje gdzie byl.
    const QString oldPath = m_path;
    const bool oldRemote = m_remote;
    QVector<Entry> oldEntries = m_entries;
    m_path = clean;
    m_remote = remote;
    m_network = Remote::isRemote(clean);
    if (!load(error)) {
        m_path = oldPath;
        m_remote = oldRemote;
        m_network = Remote::isRemote(oldPath);
        m_entries = oldEntries;
        return false;
    }
    QVector<Entry> fresh = m_entries;
    m_entries = oldEntries;

    beginResetModel();
    m_entries = fresh;
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    m_dirSizes.clear();
    m_pending.clear();
    m_spinner.stop();
    if (!m_remote)
        m_watcher.addPath(m_path); // w kontenerze nie ma powiadomien - Ctrl+R
    endResetModel();
    return true;
}

bool DirModel::reload(QString *error)
{
    QVector<Entry> old = m_entries;
    if (!load(error)) {
        m_entries = old;
        return false;
    }
    QVector<Entry> fresh = m_entries;
    m_entries = old;
    beginResetModel();
    m_entries = fresh;
    endResetModel();
    return true;
}

void DirModel::setShowHidden(bool show)
{
    if (m_showHidden == show)
        return;
    m_showHidden = show;
    if (!m_path.isEmpty())
        reload();
}

bool DirModel::load(QString *error)
{
    QVector<Entry> entries;

    const QString parentPath = Vfs::parentOf(m_path);
    if (!parentPath.isEmpty()) {
        Entry up;
        up.name = QStringLiteral("..");
        up.path = parentPath;
        up.dir = true;
        up.parent = true;
        entries.append(up);
    }

    if (m_remote) {
        QString container, inner;
        Vfs::parseDocker(m_path, &container, &inner);
        QList<Docker::Entry> list;
        if (!Docker::list(container, inner, &list, error))
            return false;
        for (const Docker::Entry &d : list) {
            if (!m_showHidden && d.name.startsWith('.'))
                continue;
            Entry e;
            e.name = d.name;
            e.path = Vfs::join(m_path, d.name);
            e.dir = d.dir;
            e.link = d.link;
            e.size = d.size;
            e.mtime = d.mtime;
            entries.append(e);
        }
    } else {
        QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System;
        if (m_showHidden)
            filters |= QDir::Hidden;
        const QFileInfoList list = QDir(m_path).entryInfoList(filters, QDir::NoSort);
        entries.reserve(entries.size() + list.size());
        for (const QFileInfo &fi : list) {
            Entry e;
            e.name = fi.fileName();
            e.path = fi.absoluteFilePath();
            e.dir = fi.isDir();
            e.link = fi.isSymLink();
            e.size = fi.isDir() ? 0 : fi.size();
            e.mtime = fi.lastModified();
            e.info = fi;
            entries.append(e);
        }
    }
    m_entries = entries;
    applySort();
    return true;
}

void DirModel::applySort()
{
    std::stable_sort(m_entries.begin(), m_entries.end(), [this](const Entry &a, const Entry &b) {
        // ".." i katalogi zawsze na gorze, niezaleznie od kierunku sortowania
        if (a.parent != b.parent)
            return a.parent;
        if (a.dir != b.dir)
            return a.dir;

        int c = 0;
        switch (m_sortColumn) {
        case Ext:
            c = m_collator.compare(extension(a), extension(b));
            break;
        case Size: {
            const qint64 sa = a.dir ? m_dirSizes.value(a.name, -1) : a.size;
            const qint64 sb = b.dir ? m_dirSizes.value(b.name, -1) : b.size;
            c = sa < sb ? -1 : (sa > sb ? 1 : 0);
            break;
        }
        case Date:
            c = a.mtime < b.mtime ? -1 : (a.mtime > b.mtime ? 1 : 0);
            break;
        default:
            break;
        }
        if (c == 0)
            c = m_collator.compare(a.name, b.name);
        return m_sortOrder == Qt::AscendingOrder ? c < 0 : c > 0;
    });
}

void DirModel::sort(int column, Qt::SortOrder order)
{
    m_sortColumn = column;
    m_sortOrder = order;

    emit layoutAboutToBeChanged();
    const QModelIndexList oldIdx = persistentIndexList();
    QStringList names;
    names.reserve(oldIdx.size());
    for (const QModelIndex &i : oldIdx)
        names << fileName(i.row());

    applySort();

    QModelIndexList newIdx;
    newIdx.reserve(oldIdx.size());
    for (int k = 0; k < oldIdx.size(); ++k) {
        const int r = rowOf(names[k]);
        newIdx << (r < 0 ? QModelIndex() : index(r, oldIdx[k].column()));
    }
    changePersistentIndexList(oldIdx, newIdx);
    emit layoutChanged();
}

QString DirModel::baseName(const Entry &e) const
{
    if (e.parent)
        return QStringLiteral("..");
    const QString ext = extension(e);
    return ext.isEmpty() ? e.name : e.name.left(e.name.size() - ext.size() - 1);
}

QString DirModel::extension(const Entry &e) const
{
    if (e.parent || e.dir)
        return QString();
    const int dot = e.name.lastIndexOf('.');
    if (dot <= 0) // brak kropki albo plik ukryty typu ".bashrc"
        return QString();
    return e.name.mid(dot + 1);
}

bool DirModel::isParentEntry(int row) const
{
    return row >= 0 && row < m_entries.size() && m_entries[row].parent;
}

bool DirModel::isDir(int row) const
{
    return row >= 0 && row < m_entries.size() && m_entries[row].dir;
}

QString DirModel::fileName(int row) const
{
    if (row < 0 || row >= m_entries.size())
        return QString();
    return m_entries[row].name;
}

QString DirModel::filePath(int row) const
{
    if (row < 0 || row >= m_entries.size())
        return QString();
    return m_entries[row].path;
}

qint64 DirModel::fileSize(int row) const
{
    if (row < 0 || row >= m_entries.size() || m_entries[row].parent)
        return 0;
    if (m_entries[row].dir)
        return m_dirSizes.value(m_entries[row].name, 0);
    return m_entries[row].size;
}

void DirModel::setDirSize(int row, qint64 size)
{
    if (!isDir(row) || isParentEntry(row))
        return;
    m_dirSizes.insert(m_entries[row].name, size);
    emit dataChanged(index(row, Size), index(row, Size));
}

bool DirModel::hasDirSize(int row) const
{
    return isDir(row) && !isParentEntry(row) && m_dirSizes.contains(m_entries[row].name);
}

int DirModel::rowOf(const QString &name) const
{
    for (int i = 0; i < m_entries.size(); ++i)
        if (fileName(i) == name)
            return i;
    return -1;
}

int DirModel::fileCount() const
{
    return (!m_entries.isEmpty() && m_entries.first().parent) ? m_entries.size() - 1 : m_entries.size();
}

int DirModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_entries.size();
}

int DirModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant DirModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_entries.size())
        return QVariant();
    const Entry &e = m_entries[index.row()];

    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case Name:
            return e.dir && !e.parent ? QStringLiteral("[%1]").arg(baseName(e)) : baseName(e);
        case Ext:
            return extension(e);
        case Size:
            if (e.dir) {
                if (!e.parent && m_pending.contains(e.name)) {
                    static const QString frames = QStringLiteral("\u280B\u2819\u2839\u2838\u283C\u2834\u2826\u2827\u2807\u280F");
                    return tr("%1 liczę").arg(frames.at(m_spinFrame % frames.size()));
                }
                if (!e.parent && m_dirSizes.contains(e.name))
                    return QLocale().toString(m_dirSizes.value(e.name));
                return e.link ? QStringLiteral("<LNK>") : QStringLiteral("<DIR>");
            }
            return QLocale().toString(e.size);
        case Date:
            return e.parent ? QString() : e.mtime.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
        }
        break;
    case Qt::DecorationRole:
        if (index.column() == Name) {
            if (e.icon.isNull()) {
                if (e.parent) {
                    e.icon = QIcon::fromTheme(QStringLiteral("go-up"), m_iconProvider.icon(QFileIconProvider::Folder));
                } else if (!m_remote && !m_network) {
                    e.icon = m_iconProvider.icon(e.info);
                } else if (e.dir) {
                    e.icon = QIcon::fromTheme(e.link ? QStringLiteral("folder-link") : QStringLiteral("folder"),
                                              m_iconProvider.icon(QFileIconProvider::Folder));
                } else { // w kontenerze i na maszynie zdalnej: ikona po rozszerzeniu (bez czytania pliku)
                    const QMimeType mt = m_mimeDb.mimeTypeForFile(e.name, QMimeDatabase::MatchExtension);
                    e.icon = QIcon::fromTheme(mt.iconName(), QIcon::fromTheme(mt.genericIconName(),
                                              m_iconProvider.icon(QFileIconProvider::File)));
                }
            }
            return e.icon;
        }
        break;
    case Qt::TextAlignmentRole:
        if (index.column() == Size)
            return int(Qt::AlignRight | Qt::AlignVCenter);
        break;
    case Qt::ToolTipRole:
        return e.parent ? QString() : e.name;
    }
    return QVariant();
}

QVariant DirModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QVariant();
    switch (section) {
    case Name: return tr("Nazwa");
    case Ext:  return tr("Rozsz.");
    case Size: return tr("Rozmiar");
    case Date: return tr("Data");
    }
    return QVariant();
}

Qt::ItemFlags DirModel::flags(const QModelIndex &index) const
{
    if (!index.isValid())
        return Qt::ItemIsDropEnabled; // upuszczenie na wolne miejsce = biezacy katalog
    if (isParentEntry(index.row()))
        return Qt::ItemIsEnabled | Qt::ItemIsDropEnabled; // ".." - nie do zaznaczenia, ale mozna upuscic
    Qt::ItemFlags f = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
    if (isDir(index.row()))
        f |= Qt::ItemIsDropEnabled;
    return f;
}

QStringList DirModel::mimeTypes() const
{
    return {QStringLiteral("text/uri-list"), QStringLiteral("application/x-totaler-paths")};
}

QMimeData *DirModel::mimeData(const QModelIndexList &indexes) const
{
    QSet<int> rows;
    for (const QModelIndex &i : indexes)
        if (i.isValid() && !isParentEntry(i.row()))
            rows.insert(i.row());
    QList<int> sorted = rows.values();
    std::sort(sorted.begin(), sorted.end());

    QList<QUrl> urls;
    QStringList paths;
    for (int r : sorted) {
        if (!m_remote)
            urls << QUrl::fromLocalFile(filePath(r));
        paths << filePath(r);
    }
    auto *md = new QMimeData;
    if (!urls.isEmpty())
        md->setUrls(urls);
    md->setText(paths.join('\n'));
    md->setData(QStringLiteral("application/x-totaler-paths"), paths.join('\n').toUtf8());
    return md;
}

Qt::DropActions DirModel::supportedDragActions() const
{
    return Qt::CopyAction | Qt::MoveAction;
}

Qt::DropActions DirModel::supportedDropActions() const
{
    return Qt::CopyAction | Qt::MoveAction;
}

bool DirModel::dropMimeData(const QMimeData *data, Qt::DropAction action, int, int, const QModelIndex &parent)
{
    if (!data)
        return false;
    QStringList files;
    if (data->hasFormat(QStringLiteral("application/x-totaler-paths"))) {
        files = QString::fromUtf8(data->data(QStringLiteral("application/x-totaler-paths"))).split('\n', Qt::SkipEmptyParts);
    } else {
        for (const QUrl &u : data->urls())
            if (u.isLocalFile())
                files << u.toLocalFile();
    }
    if (files.isEmpty())
        return false;

    const QString target = (parent.isValid() && isDir(parent.row())) ? filePath(parent.row()) : m_path;
    // Kolejkowane: wlasciwa operacja (menu, postep) dopiero po zakonczeniu przeciagania.
    QMetaObject::invokeMethod(this, [this, files, target, action]() {
        emit filesDropped(files, target, action);
    }, Qt::QueuedConnection);
    return true;
}
