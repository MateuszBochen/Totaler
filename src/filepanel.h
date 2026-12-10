#pragma once

#include "drivemanager.h"
#include "sshconnect.h"

#include <QWidget>

#include <atomic>
#include <memory>

class DirModel;
class DriveBar;
class QLineEdit;
class QLabel;
class QModelIndex;
class PanelView;
class QSplitter;
class TerminalWidget;

class FilePanel : public QWidget
{
    Q_OBJECT
public:
    explicit FilePanel(QWidget *parent = nullptr);

    QString currentPath() const;
    bool setPath(const QString &path, const QString &selectName = QString());
    void selectName(const QString &name);
    void refresh();

    QStringList selectedPaths() const;
    QString currentFilePath() const; // pusty dla ".."
    void clearSelection();

    void setActive(bool active);
    void focusView();
    void goUp();
    void goHome();
    void setShowHidden(bool show);
    void showDriveMenu();
    void openDrive(const Drive &drive);

    // Terminal pod lista plikow
    void openTerminal();      // pokaz + przejdz do katalogu panelu + fokus
    void toggleTerminal();    // pokaz/schowaj
    void hideTerminal();
    bool terminalVisible() const;
    bool terminalHasFocus() const;
    void focusTerminal();

    // Szerokosci kolumn (zapamietywane osobno dla lewego/prawego panelu)
    void saveColumns() const;
    void restoreColumns();

signals:
    void activated(FilePanel *panel);
    void switchRequested();
    void contextMenuRequested(FilePanel *panel, const QPoint &globalPos, bool onItem);
    void unmountRequested(const Drive &drive, bool powerOff);
    void connectRequested(FilePanel *panel, const SshSite &site);
    void addMediumRequested(FilePanel *panel);
    void manageConnectionsRequested(FilePanel *panel);
    void disconnectRequested(FilePanel *panel, const QString &machineKey);
    void connectionLost(FilePanel *panel, const QString &machineKey);
    void filesDropped(FilePanel *panel, const QStringList &files, const QString &targetDir,
                      Qt::DropAction action, const QPoint &globalPos);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

private:
    void openRow(int row);
    void setCursor(int row);
    void calculateDirSize(int row);
    void updateStatus();
    void fitNameColumn();

    DirModel *m_model;
    PanelView *m_view;
    DriveBar *m_driveBar;
    QString m_where, m_wherePath; // tekst "wolne: ..." i katalog, dla ktorego go policzono
    QLineEdit *m_pathEdit;
    QLabel *m_status;
    QSplitter *m_split;
    TerminalWidget *m_terminal = nullptr;
    std::shared_ptr<std::atomic_bool> m_sizeCancel; // przerwanie liczenia przy zmianie katalogu
    int m_sizeJobs = 0;
    bool m_fitting = false;
};
