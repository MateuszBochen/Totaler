#pragma once

#include "drivemanager.h"
#include "settingsdialog.h"
#include "sshconnect.h"

#include <QPointer>
#include <QSet>
#include <QKeySequence>
#include <QMainWindow>

class FilePanel;
class SearchDialog;
class QSplitter;
class QAction;
class QMenu;

extern bool g_restartRequested; // ustawiane, gdy program ma sie uruchomic ponownie

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    void bringToFront();
    // Otwiera katalog (albo katalog pliku, z kursorem na pliku) w aktywnym panelu.
    void openLocation(const QString &path);
    void showLocationProperties(const QString &path);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    FilePanel *active() const { return m_active; }
    FilePanel *other() const;
    QStringList sources() const;
    void setActivePanel(FilePanel *p);

    // Operacje na plikach
    void openCurrent();
    void transfer(bool move);
    void doTransfer(const QStringList &src, const QString &target, bool move, const QString &title);
    void copyItems() { transfer(false); }
    void moveItems() { transfer(true); }
    void makeDir();
    void makeFile();
    void deleteItems(bool permanent);
    void trashItems() { deleteItems(false); }
    void deleteItemsPermanently() { deleteItems(true); }
    void renameItem();
    void swapPanels();
    void sameDir();
    void refreshAll();
    void quitApp();
    void showSettings();

    // Schowek (zgodny z Dolphinem/Nautilusem)
    void clipboardCopy() { setClipboard(false); }
    void clipboardCut() { setClipboard(true); }
    void setClipboard(bool cut);
    void clipboardPaste();
    void copyPathToClipboard();

    void openTerminal();          // osobne okno
    void showSearch();            // Ctrl+F
    void openEmbeddedTerminal();  // pod lista plikow
    void toggleTerminal();
    void switchTerminalFocus();
    void showProperties();
    void showContextMenu(FilePanel *panel, const QPoint &globalPos, bool onItem);
    void addOpenWithMenu(QMenu *menu, const QStringList &files);
    QStringList localCopies(const QStringList &files); // pliki z kontenera -> kopie w /tmp
    void unmountDrive(const Drive &drive, bool powerOff);
    void connectSite(FilePanel *panel, const SshSite &site);
    void addMedium(FilePanel *panel);
    void manageConnections(FilePanel *panel);
    void disconnectMachine(const QString &key);
    void refreshNonLocal();
    void connectionLost(const QString &key);
    void handleDrop(FilePanel *panel, const QStringList &files, const QString &targetDir,
                    Qt::DropAction action, const QPoint &globalPos);

    QAction *addCommand(const QString &text, const QList<QKeySequence> &keys,
                        void (MainWindow::*slot)(), const QString &icon = QString());

    FilePanel *m_left;
    FilePanel *m_right;
    FilePanel *m_active;
    QSplitter *m_splitter;
    QAction *m_hiddenAction;

    QAction *m_aRename, *m_aCopy, *m_aMove, *m_aMkdir, *m_aMkfile, *m_aTrash, *m_aDelete;
    QAction *m_aClipCopy, *m_aClipCut, *m_aPaste, *m_aCopyPath, *m_aTerminal, *m_aTerminalExt, *m_aProps, *m_aRefresh, *m_aSettings, *m_aSearch;
    AppSettings m_settings;
    QSet<QString> m_lostPrompt;
    QPointer<SearchDialog> m_search; // maszyny, o ktorych zerwanie wlasnie pytamy
};
