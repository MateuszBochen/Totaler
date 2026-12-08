#pragma once

#include "drivemanager.h"
#include "sshconnect.h"

#include <QWidget>

class QHBoxLayout;
class QToolButton;
class QMenu;

// Pasek dyskow nad panelem: / ~ [pendrive] [dysk] ... oraz "▾" z pelna lista.
// Dyski sa tej maszyny, na ktorej jest panel (lokalnej albo zdalnej).
class DriveBar : public QWidget
{
    Q_OBJECT
public:
    explicit DriveBar(QWidget *parent = nullptr);

    void setCurrentPath(const QString &path);
    void showDriveMenu();

signals:
    void driveActivated(const Drive &drive);
    void unmountRequested(const Drive &drive, bool powerOff);
    void connectRequested(const SshSite &site);
    void addMediumRequested();
    void manageConnectionsRequested();
    void disconnectRequested(const QString &machineKey);
    void pathRequested(const QString &path);

private:
    void rebuild();
    void fillMenu(QMenu *menu);
    void showButtonMenu(const Drive &drive, const QPoint &globalPos);
    void updateChecked();

    QHBoxLayout *m_layout;
    QToolButton *m_more;
    QToolButton *m_machineButton; // nazwa maszyny zdalnej, na ktorej jest panel
    QList<QToolButton *> m_buttons;
    QVector<Drive> m_shown;
    QString m_path;
    QString m_machine; // klucz maszyny zdalnej panelu, "" = ten komputer
};
