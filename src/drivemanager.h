#pragma once

#include "docker.h"

#include <QIcon>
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
    QString mountPoint;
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

    QVector<Drive> drives() const { return m_drives; }
    QList<Docker::Container> containers() const { return m_containers; }
    void refresh();

    using Callback = std::function<void(const QString &mountPoint, const QString &error)>;
    void mount(const Drive &drive, Callback cb);
    void unmount(const Drive &drive, bool powerOff, Callback cb);

signals:
    void changed();

private:
    explicit DriveManager(QObject *parent = nullptr);
    void parse(const QByteArray &json);
    void refreshDocker();

    QVector<Drive> m_drives;
    QString m_signature;
    QTimer m_timer;
    QProcess *m_proc = nullptr;
    QProcess *m_dockerProc = nullptr;
    QList<Docker::Container> m_containers;
    QString m_dockerSignature;
};
