#pragma once

#include <QDialog>
#include <QList>
#include <QString>


class QListWidget;
class QLineEdit;
class QSpinBox;
class QComboBox;
class QStackedWidget;

struct SshSite
{
    QString name;
    QString host;
    QString user;       // puste = domyslny (z ~/.ssh/config albo lokalny uzytkownik)
    QString remotePath; // puste = katalog domowy na serwerze
    int port = 22;

    QString title() const;
    QString address() const; // user@host:port
    QString mountDirName() const;
    bool sameServer(const SshSite &o) const;

    static QList<SshSite> loadSaved();
    static void saveAll(const QList<SshSite> &sites);
    static void addOrUpdate(const SshSite &site, const SshSite *replacing = nullptr);
    static QStringList sshConfigHosts(); // wpisy "Host" z ~/.ssh/config
};

// "Dodaj maszyne zdalna" / "Edytuj": dane polaczenia SSH.
class MediumDialog : public QDialog
{
    Q_OBJECT
public:
    explicit MediumDialog(QWidget *parent = nullptr, const SshSite *existing = nullptr);
    SshSite site() const;
    bool connectNow() const { return m_connectNow; }

private:
    QComboBox *m_type;
    QStackedWidget *m_pages;
    QLineEdit *m_name;
    QLineEdit *m_host;
    QSpinBox *m_port;
    QLineEdit *m_user;
    QLineEdit *m_path;
    bool m_connectNow = true;
};

// Lista zapisanych polaczen: polacz / dodaj / edytuj / usun.
class ConnectionsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit ConnectionsDialog(QWidget *parent = nullptr);
    SshSite site() const { return m_chosen; }

private:
    void reload();
    int currentSavedIndex() const;

    QList<SshSite> m_saved;
    QListWidget *m_list;
    SshSite m_chosen;
};
