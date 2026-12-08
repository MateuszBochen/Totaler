#pragma once

#include "docker.h"

#include <QIcon>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVector>

#include <functional>

class QProcess;

struct Drive
{
    enum Kind { Root, Home, Internal, Removable, Optical, Network };

    Kind kind = Internal;
    QString device;       // /dev/sdb1 (puste dla katalogu domowego i sieciowych)
    QString parentDevice; // /dev/sdb - do bezpiecznego wysuniecia
    QString label;
    QString model;
    QString fsType;
    QString mountPoint;   // lokalnie widoczna sciezka (dla maszyny zdalnej - pod jej montowaniem)
    QString machine;      // klucz maszyny zdalnej, "" = ten komputer
    qint64 size = 0;
    bool mounted = false;

    QString displayName() const;
    QString description() const;
    QIcon icon() const;
    bool showInBar() const;
    bool canUnmount() const;
};

// Lista dyskow (lsblk + zamontowane wolumeny), odswiezana co kilka sekund.
// Montowanie/odmontowanie przez udisksctl - bez roota, tak jak robi to Dolphin.
class DriveManager : public QObject
{
    Q_OBJECT
public:
    static DriveManager *instance();

    // key: maszyna zdalna (Remote), "" = ten komputer
    QVector<Drive> drives(const QString &key = QString()) const;
    QList<Docker::Container> containers(const QString &key = QString()) const;
    void refresh();
    void forget(const QString &key); // po rozlaczeniu maszyny

    using Callback = std::function<void(const QString &mountPoint, const QString &error)>;
    void mount(const Drive &drive, Callback cb);
    void unmount(const Drive &drive, bool powerOff, Callback cb);

signals:
    void changed();

private:
    explicit DriveManager(QObject *parent = nullptr);
    QVector<Drive> parse(const QByteArray &json, const QString &key) const;
    void refreshDocker();
    void refreshRemote(const QString &key);
    void store(const QString &key, const QVector<Drive> &drives, const QList<Docker::Container> *containers);

    struct State
    {
        QVector<Drive> drives;
        QList<Docker::Container> containers;
        QString signature;
        QProcess *proc = nullptr;
    };
    QHash<QString, State> m_state;
    QTimer m_timer;
    QProcess *m_proc = nullptr;
    QProcess *m_dockerProc = nullptr;
};
