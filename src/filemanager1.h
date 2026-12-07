#pragma once

#include <QDBusAbstractAdaptor>
#include <QStringList>

class MainWindow;

// Usluga D-Bus org.freedesktop.FileManager1 - z niej korzystaja przegladarki
// ("Pokaz w folderze"), Thunderbird, Discord, Steam itd. zamiast domyslnego programu.
class FileManager1Adaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.FileManager1")
public:
    explicit FileManager1Adaptor(MainWindow *window);

public slots:
    void ShowFolders(const QStringList &uris, const QString &startupId);
    void ShowItems(const QStringList &uris, const QString &startupId);
    void ShowItemProperties(const QStringList &uris, const QString &startupId);

private:
    MainWindow *m_window;
};

namespace FileManager1 {

// Rejestruje usluge na magistrali sesji. Jesli nazwe ma juz inny program (np. otwarty
// Dolphin), Totaler czeka w kolejce i przejmie ja, gdy tamten ja zwolni.
void start(MainWindow *window);

// Plik aktywacji w ~/.local/share/dbus-1/services: gdy nikt nie trzyma uslugi,
// D-Bus uruchamia Totaler zamiast Dolphina. enabled=false usuwa plik.
void setActivation(bool enabled);

}
