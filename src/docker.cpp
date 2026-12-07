#include "docker.h"

#include <QApplication>
#include <QDesktopServices>
#include <QUrl>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QProgressDialog>
#include <QStandardPaths>
#include <QTemporaryDir>

// ---------------------------------------------------------------------------
// Vfs
// ---------------------------------------------------------------------------

namespace Vfs {

static const QString kScheme = QStringLiteral("docker://");

bool isDocker(const QString &path)
{
    return path.startsWith(kScheme);
}

bool parseDocker(const QString &path, QString *container, QString *inner)
{
    if (!isDocker(path))
        return false;
    const QString rest = path.mid(kScheme.size());
    const int slash = rest.indexOf('/');
    const QString c = slash < 0 ? rest : rest.left(slash);
    if (c.isEmpty())
        return false;
    if (container)
        *container = c;
    if (inner)
        *inner = QDir::cleanPath(QStringLiteral("/") + (slash < 0 ? QString() : rest.mid(slash)));
    return true;
}

QString dockerPath(const QString &container, const QString &inner)
{
    return kScheme + container + QDir::cleanPath(QStringLiteral("/") + inner);
}

QString clean(const QString &path)
{
    QString c, i;
    if (parseDocker(path, &c, &i))
        return dockerPath(c, i);
    return QDir::cleanPath(path);
}

QString join(const QString &dir, const QString &name)
{
    QString c, i;
    if (parseDocker(dir, &c, &i))
        return dockerPath(c, i + '/' + name);
    return QDir(dir).filePath(name);
}

QString parentOf(const QString &path)
{
    QString c, i;
    if (parseDocker(path, &c, &i))
        return i == QLatin1String("/") ? QString() : dockerPath(c, QFileInfo(i).path());
    QDir d(path);
    if (d.isRoot())
        return QString();
    return QFileInfo(QDir::cleanPath(path)).absolutePath();
}

QString fileName(const QString &path)
{
    QString c, i;
    if (parseDocker(path, &c, &i))
        return QFileInfo(i).fileName();
    return QFileInfo(path).fileName();
}

bool isRoot(const QString &path)
{
    return parentOf(path).isEmpty();
}

bool exists(const QString &path)
{
    QString c, i;
    if (parseDocker(path, &c, &i))
        return Docker::exec(c, {QStringLiteral("test"), QStringLiteral("-e"), i})
            || Docker::exec(c, {QStringLiteral("test"), QStringLiteral("-L"), i});
    QFileInfo fi(path);
    return fi.exists() || fi.isSymLink();
}

bool isDir(const QString &path)
{
    QString c, i;
    if (parseDocker(path, &c, &i))
        return Docker::exec(c, {QStringLiteral("test"), QStringLiteral("-d"), i});
    return QFileInfo(path).isDir();
}

bool sameContainer(const QString &a, const QString &b)
{
    QString ca, cb;
    return parseDocker(a, &ca, nullptr) && parseDocker(b, &cb, nullptr) && ca == cb;
}

bool openFile(const QString &path, QString *error)
{
    QString local = path;
    if (isDocker(path)) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        local = Docker::fetchToTemp(path, error);
        QApplication::restoreOverrideCursor();
        if (local.isEmpty())
            return false;
    }
    return QDesktopServices::openUrl(QUrl::fromLocalFile(local));
}

}

// ---------------------------------------------------------------------------
// Docker
// ---------------------------------------------------------------------------

namespace Docker {

// Uruchamia proces; jesli jest okno postepu, UI zyje i mozna anulowac.
static bool run(const QStringList &args, QByteArray *out, QString *error, QProgressDialog *progress,
                int timeoutMs = 120000)
{
    QProcess p;
    p.start(QStringLiteral("docker"), args);
    if (!p.waitForStarted(5000)) {
        if (error)
            *error = QObject::tr("Nie można uruchomić programu docker.");
        return false;
    }
    p.closeWriteChannel();
    QElapsedTimer t;
    t.start();
    while (!p.waitForFinished(progress ? 50 : 1000)) {
        if (progress) {
            QApplication::processEvents();
            if (progress->wasCanceled()) {
                p.kill();
                p.waitForFinished(2000);
                if (error)
                    *error = QObject::tr("Anulowano.");
                return false;
            }
        }
        if (p.state() == QProcess::NotRunning)
            break;
        if (!progress && t.elapsed() > timeoutMs) {
            p.kill();
            p.waitForFinished(2000);
            if (error)
                *error = QObject::tr("Przekroczono czas oczekiwania na docker.");
            return false;
        }
    }
    if (out)
        *out = p.readAllStandardOutput();
    const bool ok = p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    if (!ok && error)
        *error = QString::fromLocal8Bit(p.readAllStandardError()).trimmed();
    return ok;
}

bool available()
{
    static const bool has = !QStandardPaths::findExecutable(QStringLiteral("docker")).isEmpty();
    return has;
}

QList<Container> running(bool *ok)
{
    QList<Container> out;
    QByteArray data;
    const bool success = available()
        && run({QStringLiteral("ps"), QStringLiteral("--format"),
                QStringLiteral("{{.ID}}\t{{.Names}}\t{{.Image}}\t{{.Status}}")},
               &data, nullptr, nullptr, 5000);
    if (ok)
        *ok = success;
    if (!success)
        return out;
    for (const QByteArray &line : data.split('\n')) {
        const QList<QByteArray> f = line.split('\t');
        if (f.size() < 4)
            continue;
        out << Container{QString::fromUtf8(f[0]), QString::fromUtf8(f[1]), QString::fromUtf8(f[2]),
                         QString::fromUtf8(f[3])};
    }
    return out;
}

bool exec(const QString &container, const QStringList &cmd, QString *error, QByteArray *out,
          QProgressDialog *progress)
{
    return run(QStringList{QStringLiteral("exec"), container} + cmd, out, error, progress);
}

// Listowanie przez sh + stat: dziala w obrazach Debian/Ubuntu i Alpine (busybox).
// Dwa wywolania stat: bez -L (czy to dowiazanie) i z -L (typ/rozmiar celu).
static const char *kListScript = R"SH(
cd -- "$1" 2>/dev/null || { echo "cd: $1" >&2; exit 3; }
set -- * .[!.]* ..?*
for f in "$@"; do
  [ -e "$f" ] || [ -L "$f" ] || continue
  if [ -L "$f" ]; then l=1; else l=0; fi
  if [ -d "$f" ]; then t=d; else t=f; fi
  s=$(stat -L -c '%s %Y' -- "$f" 2>/dev/null || echo '0 0')
  printf '%s%s %s %s\n' "$t" "$l" "$s" "$f"
done
)SH";

bool list(const QString &container, const QString &inner, QList<Entry> *out, QString *error)
{
    QByteArray data;
    if (!exec(container, {QStringLiteral("sh"), QStringLiteral("-c"), QString::fromLatin1(kListScript),
                          QStringLiteral("sh"), inner},
              error, &data)) {
        if (error && (error->contains(QLatin1String("executable file not found"))
                      || error->contains(QLatin1String("no such file or directory"))))
            *error = QObject::tr("Kontener nie ma powłoki (sh) - nie da się przeglądać jego plików.\n\n%1").arg(*error);
        return false;
    }
    out->clear();
    for (const QByteArray &raw : data.split('\n')) {
        // "d0 4096 1700000000 nazwa pliku"
        const QString line = QString::fromUtf8(raw);
        if (line.size() < 4)
            continue;
        const int s1 = line.indexOf(' ');
        const int s2 = line.indexOf(' ', s1 + 1);
        const int s3 = line.indexOf(' ', s2 + 1);
        if (s1 != 2 || s2 < 0 || s3 < 0)
            continue;
        Entry e;
        e.dir = line.at(0) == QLatin1Char('d');
        e.link = line.at(1) == QLatin1Char('1');
        e.size = line.mid(s1 + 1, s2 - s1 - 1).toLongLong();
        e.mtime = QDateTime::fromSecsSinceEpoch(line.mid(s2 + 1, s3 - s2 - 1).toLongLong());
        e.name = line.mid(s3 + 1);
        if (!e.name.isEmpty())
            out->append(e);
    }
    return true;
}

// "kontener:/sciezka" dla docker cp
static QString cpArg(const QString &path)
{
    QString c, i;
    if (Vfs::parseDocker(path, &c, &i))
        return c + ':' + i;
    return path;
}

bool copy(const QString &src, const QString &dst, QProgressDialog *progress, QString *error)
{
    if (progress) {
        progress->setLabelText(src);
        QApplication::processEvents();
    }
    QString sc, si, dc, di;
    const bool srcDocker = Vfs::parseDocker(src, &sc, &si);
    const bool dstDocker = Vfs::parseDocker(dst, &dc, &di);

    if (!srcDocker && !dstDocker) {
        if (error)
            *error = QObject::tr("Wewnętrzny błąd: kopiowanie lokalne przez docker.");
        return false;
    }
    // W obrebie jednego kontenera - zwykle cp -a w srodku
    if (srcDocker && dstDocker && sc == dc) {
        const QString from = Vfs::isDir(dst) && Vfs::isDir(src) ? si + QStringLiteral("/.") : si;
        return exec(sc, {QStringLiteral("cp"), QStringLiteral("-a"), from, di}, error, nullptr, progress);
    }
    // Miedzy roznymi kontenerami - przez katalog tymczasowy
    if (srcDocker && dstDocker) {
        QTemporaryDir tmp;
        if (!tmp.isValid()) {
            if (error)
                *error = QObject::tr("Nie można utworzyć katalogu tymczasowego.");
            return false;
        }
        const QString local = tmp.filePath(Vfs::fileName(src));
        return copy(src, local, progress, error) && copy(local, dst, progress, error);
    }
    // Lokalny <-> kontener: docker cp. Gdy cel istnieje i oba sa katalogami,
    // "zrodlo/." laczy zawartosc zamiast tworzyc podkatalog.
    QString from = cpArg(src);
    if (Vfs::isDir(src) && Vfs::isDir(dst))
        from += QStringLiteral("/.");
    return run({QStringLiteral("cp"), from, cpArg(dst)}, nullptr, error, progress);
}

bool remove(const QString &path, QString *error)
{
    QString c, i;
    if (!Vfs::parseDocker(path, &c, &i))
        return false;
    if (i == QLatin1String("/")) {
        if (error)
            *error = QObject::tr("Odmowa usunięcia katalogu głównego kontenera.");
        return false;
    }
    return exec(c, {QStringLiteral("rm"), QStringLiteral("-rf"), QStringLiteral("--"), i}, error);
}

bool move(const QString &src, const QString &dst, QProgressDialog *progress, QString *error)
{
    if (Vfs::sameContainer(src, dst) && !Vfs::exists(dst)) {
        QString c, si, di;
        Vfs::parseDocker(src, &c, &si);
        Vfs::parseDocker(dst, nullptr, &di);
        return exec(c, {QStringLiteral("mv"), QStringLiteral("--"), si, di}, error, nullptr, progress);
    }
    if (!copy(src, dst, progress, error))
        return false;
    if (Vfs::isDocker(src))
        return remove(src, error);
    QFileInfo fi(src);
    const bool ok = fi.isDir() && !fi.isSymLink() ? QDir(src).removeRecursively() : QFile::remove(src);
    if (!ok && error)
        *error = QObject::tr("Skopiowano, ale nie udało się usunąć źródła: %1").arg(src);
    return ok;
}

bool makeDir(const QString &path, QString *error)
{
    QString c, i;
    return Vfs::parseDocker(path, &c, &i)
        && exec(c, {QStringLiteral("mkdir"), QStringLiteral("-p"), QStringLiteral("--"), i}, error);
}

bool makeFile(const QString &path, QString *error)
{
    QString c, i;
    if (!Vfs::parseDocker(path, &c, &i))
        return false;
    if (Vfs::exists(path)) {
        if (error)
            *error = QObject::tr("Plik już istnieje.");
        return false;
    }
    return exec(c, {QStringLiteral("touch"), QStringLiteral("--"), i}, error);
}

bool rename(const QString &from, const QString &to, QString *error)
{
    QString c, fi, ti;
    if (!Vfs::parseDocker(from, &c, &fi) || !Vfs::parseDocker(to, nullptr, &ti))
        return false;
    return exec(c, {QStringLiteral("mv"), QStringLiteral("--"), fi, ti}, error);
}

qint64 diskUsage(const QString &path)
{
    QString c, i;
    QByteArray out;
    if (!Vfs::parseDocker(path, &c, &i)
        || !exec(c, {QStringLiteral("du"), QStringLiteral("-sk"), QStringLiteral("--"), i}, nullptr, &out))
        return -1;
    return out.split('\t').value(0).trimmed().toLongLong() * 1024;
}

QString fetchToTemp(const QString &path, QString *error)
{
    QString c, i;
    if (!Vfs::parseDocker(path, &c, &i))
        return path;
    const QString dir = QDir::tempPath() + QStringLiteral("/totaler-docker/") + c + QFileInfo(i).path();
    QDir().mkpath(dir);
    const QString local = dir + '/' + QFileInfo(i).fileName();
    if (QFileInfo::exists(local))
        QFile::remove(local);
    if (!run({QStringLiteral("cp"), c + ':' + i, local}, nullptr, error, nullptr))
        return QString();
    return local;
}

bool openTerminal(const QString &path)
{
    QString c, i;
    if (!Vfs::parseDocker(path, &c, &i))
        return false;
    const QStringList dockerCmd = {QStringLiteral("docker"), QStringLiteral("exec"), QStringLiteral("-it"),
                                   QStringLiteral("-w"), i, c, QStringLiteral("sh"), QStringLiteral("-c"),
                                   QStringLiteral("command -v bash >/dev/null && exec bash || exec sh")};
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper();
    if (desktop.contains(QLatin1String("KDE")) && !QStandardPaths::findExecutable(QStringLiteral("konsole")).isEmpty())
        return QProcess::startDetached(QStringLiteral("konsole"), QStringList{QStringLiteral("-e")} + dockerCmd);
    return QProcess::startDetached(QStringLiteral("x-terminal-emulator"), QStringList{QStringLiteral("-e")} + dockerCmd);
}

}
