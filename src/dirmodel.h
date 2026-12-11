#pragma once

#include <QAbstractTableModel>
#include <QCollator>
#include <QDateTime>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QSet>
#include <QIcon>
#include <QMimeDatabase>
#include <QTimer>
#include <QVector>

#include "vfs/filesystem.h"

// Plaska lista zawartosci jednego katalogu, w stylu "commandera":
// ".." zawsze na pierwszym miejscu, potem katalogi, potem pliki.
class DirModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column { Name, Ext, Size, Date, ColumnCount };

    explicit DirModel(QObject *parent = nullptr);

    bool setPath(const QString &path, QString *error = nullptr);
    QString path() const { return m_path; }
    bool reload(QString *error = nullptr);
    const Vfs::FsPtr &fileSystem() const { return m_fs; }
    void setShowHidden(bool show);

    bool isParentEntry(int row) const;
    bool isDir(int row) const;
    QString fileName(int row) const;   // ".." dla wpisu katalogu nadrzednego
    QString filePath(int row) const;
    qint64 fileSize(int row) const;
    int rowOf(const QString &name) const;
    int fileCount() const;             // bez ".."
    void setDirSize(int row, qint64 size); // policzony rozmiar katalogu (Spacja)
    bool hasDirSize(int row) const;
    // Liczenie rozmiaru w tle (Spacja) - w kolumnie Rozmiar kreci sie wskaznik
    void setSizePending(const QString &name, bool pending);
    bool isSizePending(const QString &name) const { return m_pending.contains(name); }
    void setDirSizeByName(const QString &name, qint64 size);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    void sort(int column, Qt::SortOrder order) override;

    // Drag & drop
    QStringList mimeTypes() const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;
    Qt::DropActions supportedDragActions() const override;
    Qt::DropActions supportedDropActions() const override;
    bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                      const QModelIndex &parent) override;

signals:
    void directoryChanged(); // zawartosc katalogu zmienila sie na dysku
    void filesDropped(const QStringList &files, const QString &targetDir, Qt::DropAction action);

private:
    struct Entry {
        QString name;
        QString path;
        bool dir = false;
        bool link = false;
        bool parent = false;
        qint64 size = 0;
        QDateTime mtime;
        QFileInfo info; // tylko dla plikow lokalnych (ikony)
        mutable QIcon icon;
    };

    bool load(QString *error);
    void applySort();
    QString baseName(const Entry &e) const;
    QString extension(const Entry &e) const;

    QString m_path;
    Vfs::FsPtr m_fs; // system plikow biezacego katalogu (lokalny, maszyna zdalna, kontener...)
    QVector<Entry> m_entries;
    QHash<QString, qint64> m_dirSizes; // nazwa katalogu -> rozmiar
    QSet<QString> m_pending;
    QTimer m_spinner;
    int m_spinFrame = 0;
    bool m_showHidden = false;
    int m_sortColumn = Name;
    Qt::SortOrder m_sortOrder = Qt::AscendingOrder;
    QCollator m_collator;
    QFileIconProvider m_iconProvider;
    QMimeDatabase m_mimeDb;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
