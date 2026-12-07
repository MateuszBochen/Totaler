#pragma once

#include <QIcon>
#include <QList>
#include <QString>
#include <QStringList>

// Aplikacje z plikow .desktop, ktore potrafia otworzyc dany typ pliku
// (do menu "Otworz za pomoca").
struct DesktopApp
{
    QString id;   // np. org.kde.kate.desktop
    QString name;
    QString exec;
    QString iconName;
    QString filePath;
    QStringList mimeTypes;
    bool terminal = false;

    QIcon icon() const;
};

namespace AppFinder {

// Domyslna aplikacja jest pierwsza na liscie.
QList<DesktopApp> appsFor(const QString &filePath);
bool launch(const DesktopApp &app, const QStringList &files);
bool launchCommand(const QString &command, const QStringList &files);
bool openTerminal(const QString &dir);

}
