#include "docker.h"
#include "remote.h"
#include "vfs/progress.h"

#include <QElapsedTimer>
#include <QProcess>
#include <QStandardPaths>

// ---------------------------------------------------------------------------
// Docker
// ---------------------------------------------------------------------------

namespace Docker {

// "klucz:kontener" (maszyna zdalna) albo "kontener" (lokalnie)
static void splitRef(const QString &ref, QString *key, QString *name)
{
    const int colon = ref.indexOf(':');
    if (key)
        *key = colon > 0 ? ref.left(colon) : QString();
    if (name)
        *name = colon > 0 ? ref.mid(colon + 1) : ref;
}

static bool runLocal(const QStringList &args, QByteArray *out, QString *error, Progress *progress,
                     int timeoutMs);

// docker lokalnie albo na maszynie zdalnej (przez jej polaczenie SSH).
bool run(const QString &key, const QStringList &args, QByteArray *out, QString *error,
         Progress *progress, int timeoutMs)
{
    if (key.isEmpty())
        return runLocal(args, out, error, progress, timeoutMs);
    QStringList quoted;
    for (const QString &a : args)
        quoted << Remote::shellQuote(a);
    return Remote::run(key, QStringLiteral("docker ") + quoted.join(' '), out, error, progress,
                       progress ? 0 : timeoutMs);
}

static bool runLocal(const QStringList &args, QByteArray *out, QString *error, Progress *progress,
                     int timeoutMs)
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
            progress->poll();
            if (progress->isCanceled()) {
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

QList<Container> running(bool *ok, const QString &key)
{
    QList<Container> out;
    QByteArray data;
    const bool success = (!key.isEmpty() || available())
        && run(key, {QStringLiteral("ps"), QStringLiteral("--format"),
                     QStringLiteral("{{.ID}}\t{{.Names}}\t{{.Image}}\t{{.Status}}")},
               &data, nullptr, nullptr, 8000);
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
          Progress *progress)
{
    QString key, name;
    splitRef(container, &key, &name);
    return run(key, QStringList{QStringLiteral("exec"), name} + cmd, out, error, progress, 120000);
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

}
