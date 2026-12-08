#include "filemanager1.h"
#include "mainwindow.h"
#include "settingsdialog.h"

#include <QApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

namespace {

const char *kService = "org.freedesktop.FileManager1";
const char *kPath = "/org/freedesktop/FileManager1";

QString localPath(const QString &uri)
{
    const QUrl url = QUrl::fromUserInput(uri, QDir::homePath(), QUrl::AssumeLocalFile);
    return url.isLocalFile() ? QFileInfo(url.toLocalFile()).absoluteFilePath() : QString();
}

QString firstLocal(const QStringList &uris)
{
    for (const QString &u : uris) {
        const QString p = localPath(u);
        if (!p.isEmpty())
            return p;
    }
    return QString();
}

void activate(MainWindow *w, const QString &startupId)
{
    // Wayland: token xdg-activation od programu wywolujacego pozwala oknu wyjsc na wierzch.
    if (!startupId.isEmpty())
        qputenv("XDG_ACTIVATION_TOKEN", startupId.toUtf8());
    w->bringToFront();
}

// D-Bus nie zauwaza nowego katalogu ~/.local/share/dbus-1/services, jesli go wczesniej nie bylo
void reloadBusConfig()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected())
        bus.call(QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
                                                QStringLiteral("org.freedesktop.DBus"), QStringLiteral("ReloadConfig")),
                 QDBus::NoBlock);
}

// Tryb wielu okien: lokalizacja otwiera sie w nowym oknie (nowy proces Totalera).
bool openInNewWindow(const QString &path, const QString &startupId)
{
    if (!AppSettings::load().multipleWindows)
        return false;
    QProcess proc;
    proc.setProgram(QApplication::applicationFilePath());
    proc.setArguments({path});
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    if (env.contains(QStringLiteral("TOTALER_FORCED_XCB"))) { // xcb ustawil sam Totaler - nowe okno wybierze od nowa
        env.remove(QStringLiteral("QT_QPA_PLATFORM"));
        env.remove(QStringLiteral("TOTALER_FORCED_XCB"));
    }
    if (!startupId.isEmpty())
        env.insert(QStringLiteral("XDG_ACTIVATION_TOKEN"), startupId);
    proc.setProcessEnvironment(env);
    return proc.startDetached();
}

QString serviceFilePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/dbus-1/services/org.freedesktop.FileManager1.service");
}

}

FileManager1Adaptor::FileManager1Adaptor(MainWindow *window)
    : QDBusAbstractAdaptor(window)
    , m_window(window)
{
}

void FileManager1Adaptor::ShowFolders(const QStringList &uris, const QString &startupId)
{
    const QString p = firstLocal(uris);
    if (!p.isEmpty() && openInNewWindow(p, startupId))
        return;
    if (!p.isEmpty())
        m_window->openLocation(p);
    activate(m_window, startupId);
}

void FileManager1Adaptor::ShowItems(const QStringList &uris, const QString &startupId)
{
    // Katalog pliku z kursorem na pliku (openLocation robi to dla plikow)
    const QString p = firstLocal(uris);
    if (!p.isEmpty() && openInNewWindow(p, startupId))
        return;
    if (!p.isEmpty())
        m_window->openLocation(p);
    activate(m_window, startupId);
}

void FileManager1Adaptor::ShowItemProperties(const QStringList &uris, const QString &startupId)
{
    const QString p = firstLocal(uris);
    activate(m_window, startupId);
    if (!p.isEmpty())
        m_window->showLocationProperties(p);
}

namespace FileManager1 {

void start(MainWindow *window)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;
    new FileManager1Adaptor(window);
    bus.registerObject(QString::fromLatin1(kPath), window);
    if (QDBusConnectionInterface *iface = bus.interface())
        iface->registerService(QString::fromLatin1(kService),
                               QDBusConnectionInterface::QueueService,
                               QDBusConnectionInterface::AllowReplacement);
}

void setActivation(bool enabled)
{
    const QString file = serviceFilePath();
    if (!enabled) {
        // usuwamy tylko wlasny plik
        QFile f(file);
        if (f.open(QIODevice::ReadOnly) && f.readAll().contains("totaler")) {
            f.close();
            QFile::remove(file);
            reloadBusConfig();
        }
        return;
    }
    // Gdy Totaler zostanie odinstalowany, plik nie zepsuje "Pokaz w folderze":
    // wtedy startuje Dolphin, tak jak bez tego pliku.
    const QString exe = QApplication::applicationFilePath();
    const QByteArray content =
        "# Utworzone przez Totaler (Ustawienia -> \"Pokaz w folderze\"). Usun, aby wrocic do Dolphina.\n"
        "[D-BUS Service]\n"
        "Name=org.freedesktop.FileManager1\n"
        "Exec=/bin/sh -c 'if [ -x /usr/bin/totaler ]; then exec /usr/bin/totaler; "
        "elif [ -x \"" + exe.toUtf8() + "\" ]; then exec \"" + exe.toUtf8() + "\"; "
        "else exec /usr/bin/dolphin --daemon; fi'\n";
    QFile existing(file);
    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == content)
        return;
    existing.close();
    QDir().mkpath(QFileInfo(file).absolutePath());
    QFile f(file);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(content);
        f.close();
        reloadBusConfig();
    }
}

}
