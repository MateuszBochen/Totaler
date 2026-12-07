#include "appfinder.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QMimeDatabase>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>

QIcon DesktopApp::icon() const
{
    if (iconName.isEmpty())
        return QIcon::fromTheme(QStringLiteral("application-x-executable"));
    if (QFileInfo(iconName).isAbsolute())
        return QIcon(iconName);
    return QIcon::fromTheme(iconName, QIcon::fromTheme(QStringLiteral("application-x-executable")));
}

namespace {

bool parseDesktopFile(const QString &path, DesktopApp *app)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;

    const QString lang = QLocale().name();           // pl_PL
    const QString shortLang = lang.section('_', 0, 0); // pl
    QString name, nameLang, nameShort, type;
    bool inMain = false, hidden = false;

    QTextStream in(&f);
    in.setCodec("UTF-8");
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.startsWith('[')) {
            inMain = line == QLatin1String("[Desktop Entry]");
            continue;
        }
        if (!inMain || line.startsWith('#'))
            continue;
        const int eq = line.indexOf('=');
        if (eq < 0)
            continue;
        const QString key = line.left(eq).trimmed();
        const QString val = line.mid(eq + 1).trimmed();
        if (key == QLatin1String("Type")) type = val;
        else if (key == QLatin1String("Name")) name = val;
        else if (key == QStringLiteral("Name[%1]").arg(lang)) nameLang = val;
        else if (key == QStringLiteral("Name[%1]").arg(shortLang)) nameShort = val;
        else if (key == QLatin1String("Exec")) app->exec = val;
        else if (key == QLatin1String("Icon")) app->iconName = val;
        else if (key == QLatin1String("MimeType")) app->mimeTypes = val.split(';', Qt::SkipEmptyParts);
        else if (key == QLatin1String("Terminal")) app->terminal = val == QLatin1String("true");
        else if ((key == QLatin1String("NoDisplay") || key == QLatin1String("Hidden")) && val == QLatin1String("true"))
            hidden = true;
    }
    app->name = !nameLang.isEmpty() ? nameLang : (!nameShort.isEmpty() ? nameShort : name);
    app->filePath = path;
    return type == QLatin1String("Application") && !hidden && !app->exec.isEmpty() && !app->name.isEmpty();
}

// Wszystkie aplikacje; wczesniejsze katalogi (~/.local) maja pierwszenstwo.
const QList<DesktopApp> &allApps()
{
    static QList<DesktopApp> apps;
    static bool loaded = false;
    if (loaded)
        return apps;
    loaded = true;

    QSet<QString> seen;
    for (const QString &dir : QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation)) {
        QDirIterator it(dir, {QStringLiteral("*.desktop")}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString id = QDir(dir).relativeFilePath(path).replace('/', '-');
            if (seen.contains(id))
                continue;
            seen.insert(id);
            DesktopApp app;
            app.id = id;
            if (parseDesktopFile(path, &app))
                apps << app;
        }
    }
    return apps;
}

// Domyslne aplikacje z mimeapps.list ([Default Applications]).
QStringList defaultAppIds(const QString &mime)
{
    QStringList files;
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").section(':', 0, 0).toLower();
    for (const QString &dir : QStandardPaths::standardLocations(QStandardPaths::GenericConfigLocation)) {
        if (!desktop.isEmpty())
            files << dir + '/' + desktop + QStringLiteral("-mimeapps.list");
        files << dir + QStringLiteral("/mimeapps.list");
    }
    for (const QString &dir : QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation))
        files << dir + QStringLiteral("/mimeapps.list");

    QStringList out;
    for (const QString &path : files) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        bool inDefaults = false;
        QTextStream in(&f);
        while (!in.atEnd()) {
            const QString line = in.readLine().trimmed();
            if (line.startsWith('[')) {
                inDefaults = line == QLatin1String("[Default Applications]");
                continue;
            }
            if (inDefaults && line.startsWith(mime + '='))
                out << line.mid(mime.size() + 1).split(';', Qt::SkipEmptyParts);
        }
    }
    return out;
}

QString expandArg(QString arg, const QStringList &files, bool *usedFiles)
{
    const QString first = files.value(0);
    if (arg.contains(QLatin1String("%f"))) { arg.replace(QLatin1String("%f"), first); *usedFiles = true; }
    if (arg.contains(QLatin1String("%u"))) { arg.replace(QLatin1String("%u"), QUrl::fromLocalFile(first).toString()); *usedFiles = true; }
    static const QStringList drop = {QStringLiteral("%i"), QStringLiteral("%c"), QStringLiteral("%k"),
                                     QStringLiteral("%d"), QStringLiteral("%D"), QStringLiteral("%n"),
                                     QStringLiteral("%N"), QStringLiteral("%v"), QStringLiteral("%m")};
    for (const QString &d : drop)
        arg.remove(d);
    arg.replace(QLatin1String("%%"), QLatin1String("%"));
    return arg;
}

bool startExec(const QString &exec, const QStringList &files, bool terminal)
{
    const QStringList tokens = QProcess::splitCommand(exec);
    if (tokens.isEmpty())
        return false;

    QStringList args;
    bool used = false;
    for (const QString &t : tokens) {
        if (t == QLatin1String("%F")) {
            args << files;
            used = true;
        } else if (t == QLatin1String("%U")) {
            for (const QString &f : files)
                args << QUrl::fromLocalFile(f).toString();
            used = true;
        } else {
            const QString e = expandArg(t, files, &used);
            if (!e.isEmpty())
                args << e;
        }
    }
    if (!used)
        args << files;

    if (terminal) {
        args.prepend(QStringLiteral("-e"));
        args.prepend(QStringLiteral("x-terminal-emulator"));
    }

    const QString program = args.takeFirst();
    const QString workDir = files.isEmpty() ? QDir::homePath() : QFileInfo(files.first()).absolutePath();
    return QProcess::startDetached(program, args, workDir);
}

bool takesSingleFile(const QString &exec)
{
    return !exec.contains(QLatin1String("%F")) && !exec.contains(QLatin1String("%U"))
        && (exec.contains(QLatin1String("%f")) || exec.contains(QLatin1String("%u")));
}

} // namespace

namespace AppFinder {

QList<DesktopApp> appsFor(const QString &filePath)
{
    QMimeDatabase db;
    const QMimeType mime = db.mimeTypeForFile(filePath);
    QStringList wanted = {mime.name()};
    wanted << mime.aliases() << mime.allAncestors();

    QList<DesktopApp> result;
    QSet<QString> added;
    // Najpierw dopasowanie dokladnego typu, potem typow nadrzednych (np. text/plain)
    for (const QString &m : wanted) {
        for (const DesktopApp &app : allApps()) {
            if (!added.contains(app.id) && app.mimeTypes.contains(m)) {
                result << app;
                added.insert(app.id);
            }
        }
    }

    // Domyslna aplikacja na poczatek
    const QStringList defaults = defaultAppIds(mime.name());
    for (int d = defaults.size() - 1; d >= 0; --d) {
        for (int i = 0; i < result.size(); ++i) {
            if (result[i].id == defaults[d]) {
                result.move(i, 0);
                break;
            }
        }
    }
    return result;
}

bool launch(const DesktopApp &app, const QStringList &files)
{
    if (takesSingleFile(app.exec) && files.size() > 1) {
        bool ok = true;
        for (const QString &f : files)
            ok = startExec(app.exec, {f}, app.terminal) && ok;
        return ok;
    }
    return startExec(app.exec, files, app.terminal);
}

bool launchCommand(const QString &command, const QStringList &files)
{
    return startExec(command, files, false);
}

bool openTerminal(const QString &dir)
{
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper();
    if (desktop.contains(QLatin1String("KDE")) && !QStandardPaths::findExecutable(QStringLiteral("konsole")).isEmpty())
        return QProcess::startDetached(QStringLiteral("konsole"), {QStringLiteral("--workdir"), dir}, dir);
    if (!QStandardPaths::findExecutable(QStringLiteral("x-terminal-emulator")).isEmpty())
        return QProcess::startDetached(QStringLiteral("x-terminal-emulator"), {}, dir);
    for (const QString &t : {QStringLiteral("gnome-terminal"), QStringLiteral("konsole"),
                             QStringLiteral("xfce4-terminal"), QStringLiteral("xterm")})
        if (!QStandardPaths::findExecutable(t).isEmpty())
            return QProcess::startDetached(t, {}, dir);
    return false;
}

}
