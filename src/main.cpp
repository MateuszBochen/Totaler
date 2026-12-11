#include "mainwindow.h"
#include "filemanager1.h"
#include "settingsdialog.h"
#include "remote.h"

#include <QApplication>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QLocale>
#include <QLibraryInfo>
#include <QTranslator>
#include <QTimer>
#include <QUrl>
#include <QFileInfo>
#include <QDir>
#include <QEvent>
#include <QWidget>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>

// Okienka dialogowe i menu zawsze nieprzezroczyste - nawet gdy styl
// (np. Kvantum z "translucent_windows") robi przezroczyste wszystkie okna.
// Glowne okno zostaje bez zmian (motyw + wlasne ustawienie przezroczystosci).
class OpaquePopups : public QObject
{
public:
    using QObject::QObject;

private:
    // Motyw KDE dla Qt5 w Plasmie 6 nie tlumaczy standardowych przyciskow ("Yes"/"No"
    // zamiast "Tak"/"Nie"). Podmieniamy angielskie napisy na tlumaczenia z qtbase_pl.
    static void translateButtons(QDialogButtonBox *box)
    {
        static const QList<QPair<QDialogButtonBox::StandardButton, const char *>> sources = {
            {QDialogButtonBox::Ok, "OK"}, {QDialogButtonBox::Save, "Save"}, {QDialogButtonBox::SaveAll, "Save All"},
            {QDialogButtonBox::Open, "Open"}, {QDialogButtonBox::Yes, "&Yes"}, {QDialogButtonBox::YesToAll, "Yes to &All"},
            {QDialogButtonBox::No, "&No"}, {QDialogButtonBox::NoToAll, "N&o to All"}, {QDialogButtonBox::Abort, "Abort"},
            {QDialogButtonBox::Retry, "Retry"}, {QDialogButtonBox::Ignore, "Ignore"}, {QDialogButtonBox::Close, "Close"},
            {QDialogButtonBox::Cancel, "Cancel"}, {QDialogButtonBox::Discard, "Discard"}, {QDialogButtonBox::Help, "Help"},
            {QDialogButtonBox::Apply, "Apply"}, {QDialogButtonBox::Reset, "Reset"},
            {QDialogButtonBox::RestoreDefaults, "Restore Defaults"},
        };
        auto plain = [](QString t) { return t.remove(QLatin1Char('&')); };
        for (const auto &src : sources) {
            QPushButton *b = box->button(src.first);
            if (!b)
                continue;
            const QString english = QString::fromLatin1(src.second);
            const QString translated = QCoreApplication::translate("QPlatformTheme", src.second);
            if (translated != english && plain(b->text()) == plain(english))
                b->setText(translated);
        }
    }

protected:
    bool eventFilter(QObject *obj, QEvent *event) override
    {
        if (event->type() != QEvent::Polish && event->type() != QEvent::Show)
            return false;
        if (event->type() == QEvent::Show)
            if (auto *box = qobject_cast<QDialogButtonBox *>(obj))
                translateButtons(box);
        auto *w = qobject_cast<QWidget *>(obj);
        if (!w || !w->isWindow())
            return false;
        const Qt::WindowType t = w->windowType();
        if (t != Qt::Dialog && t != Qt::Sheet && t != Qt::Popup)
            return false;

        if (event->type() == QEvent::Polish && !w->testAttribute(Qt::WA_WState_Created)) {
            // Utworz okno bez kanalu alfa, zanim styl zdazy je oznaczyc jako przezroczyste.
            w->setAttribute(Qt::WA_TranslucentBackground, false);
            w->winId();
        } else if (event->type() == QEvent::Show) {
            // Styl mogl ponownie ustawic flage - zdejmij ja. Kvantum ustawia tez
            // WA_NoSystemBackground (tlo malowal sam, polprzezroczyste), wiec bez
            // autoFillBackground okno nie mialoby tla w ogole.
            w->setAttribute(Qt::WA_TranslucentBackground, false);
            w->setAttribute(Qt::WA_NoSystemBackground, false);
            w->setAutoFillBackground(true);
            w->setWindowOpacity(1.0);
        }
        return false;
    }
};

// Jedna instancja: jesli aplikacja juz dziala, nowy proces tylko
// wysyla jej sygnal "pokaz sie" i od razu konczy dzialanie.
int main(int argc, char *argv[])
{
    // Uruchomiony przez ssh jako SSH_ASKPASS - tylko podaje haslo z okienka Totalera
    if (!qEnvironmentVariableIsEmpty("TOTALER_ASKPASS_SERVER"))
        return Remote::askpassMain(argc, argv);

    // Na Waylandzie zawsze przez XWayland: Qt5 na natywnym Waylandzie (Plasma 6)
    // gubi odswiezanie okna (dziury, stara zawartosc do czasu najechania mysza)
    // i nie obsluguje przezroczystosci okna. Mozna to obejsc ustawiajac QT_QPA_PLATFORM.
    if (qEnvironmentVariable("XDG_SESSION_TYPE") == QLatin1String("wayland")
        && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    {
        qputenv("QT_QPA_PLATFORM", "xcb");
        qputenv("TOTALER_FORCED_XCB", "1"); // nowe okna (procesy) wybieraja platforme od nowa
    }

    QApplication app(argc, argv);
    app.installEventFilter(new OpaquePopups(&app));

    // Jezyk interfejsu: z ustawien albo systemowy (polski jest w kodzie, reszta z plikow .qm)
    const QString lang = AppSettings::effectiveLanguage(AppSettings::load().language);
    QLocale::setDefault(QLocale(lang));
    // Tlumaczenia samego Qt (przyciski Tak/Nie/Anuluj w oknach pytan itd.)
    auto *qtTr = new QTranslator(&app);
    if (qtTr->load(QLocale(lang), QStringLiteral("qtbase"), QStringLiteral("_"),
                   QLibraryInfo::location(QLibraryInfo::TranslationsPath)))
        app.installTranslator(qtTr);
    if (lang != QLatin1String("pl")) {
        // Zainstalowane (/usr/share/totaler/translations) albo obok programu (build/translations)
        auto *appTr = new QTranslator(&app);
        for (const QString &dir : {QCoreApplication::applicationDirPath() + QStringLiteral("/translations"),
                                   QCoreApplication::applicationDirPath() + QStringLiteral("/../share/totaler/translations")}) {
            if (appTr->load(QStringLiteral("totaler_") + lang, dir)) {
                app.installTranslator(appTr);
                break;
            }
        }
    }
    QApplication::setApplicationName("Totaler");
    QApplication::setOrganizationName("totaler");
    QApplication::setApplicationVersion("0.1.0");
    QApplication::setDesktopFileName(QStringLiteral("totaler")); // Wayland: powiazanie okna z .desktop (ikona na pasku)

    QIcon appIcon;
    appIcon.addFile(QStringLiteral(":/icons/totaler.svg"));
    for (int s : {16, 32, 48, 256})
        appIcon.addFile(QStringLiteral(":/icons/totaler-%1.png").arg(s), QSize(s, s));
    QApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("totaler"), appIcon));

    const QString key = QStringLiteral("totaler-") + QString::fromLocal8Bit(qgetenv("USER"));

    // "totaler /sciezka" albo "totaler file:///sciezka" (gdy Totaler jest domyslnym
    // menedzerem plikow) - otworz ta lokalizacje w aktywnym panelu.
    QString openPath;
    for (const QString &arg : app.arguments().mid(1)) {
        if (arg.startsWith(QLatin1Char('-')))
            continue;
        const QUrl url = QUrl::fromUserInput(arg, QDir::currentPath(), QUrl::AssumeLocalFile);
        if (url.isLocalFile()) {
            openPath = QFileInfo(url.toLocalFile()).absoluteFilePath();
            break;
        }
    }

    const bool multipleWindows = AppSettings::load().multipleWindows;
    bool otherRunning = false;
    {
        QLocalSocket probe;
        probe.connectToServer(key);
        otherRunning = probe.waitForConnected(300);
        if (otherRunning && !multipleWindows) {
            // Tryb jednego okna: przekaz sciezke do dzialajacego okna i zakoncz
            if (!openPath.isEmpty())
                probe.write("open " + openPath.toUtf8() + "\n");
            probe.write("raise\n");
            probe.waitForBytesWritten(300);
            probe.disconnectFromServer();
            return 0;
        }
    }

    // Serwer pojedynczej instancji prowadzi tylko pierwsze okno (przy wielu oknach
    // kolejne go nie ruszaja - nie wolno usunac gniazda dzialajacego okna).
    QLocalServer server;
    if (!otherRunning) {
        QLocalServer::removeServer(key); // sprzatanie po ewentualnym crashu
        server.setSocketOptions(QLocalServer::UserAccessOption);
        server.listen(key);
    }

    Remote::cleanupStale(); // stare/martwe polaczenia z maszynami zdalnymi
    MainWindow w;
    w.show();
    if (!openPath.isEmpty()) {
        w.openLocation(openPath);
        // Uruchomiony, zeby cos pokazac (np. "Pokaz w folderze") - okno na wierzch
        QTimer::singleShot(300, &w, &MainWindow::bringToFront);
    }

    // "Pokaz w folderze" (przegladarki itd.) przez org.freedesktop.FileManager1
    FileManager1::setActivation(AppSettings::load().fileManagerService);
    FileManager1::start(&w);

    QObject::connect(&server, &QLocalServer::newConnection, [&]() {
        while (QLocalSocket *c = server.nextPendingConnection()) {
            // Druga instancja przesyla polecenia liniami: "open <sciezka>", "raise".
            auto handle = [c, &w]() {
                while (c->canReadLine()) {
                    const QString line = QString::fromUtf8(c->readLine()).trimmed();
                    if (line.startsWith(QLatin1String("open ")))
                        w.openLocation(line.mid(5));
                    else if (line == QLatin1String("raise"))
                        w.bringToFront();
                }
            };
            QObject::connect(c, &QLocalSocket::readyRead, c, handle);
            QObject::connect(c, &QLocalSocket::disconnected, c, [c, handle]() {
                handle();
                c->deleteLater();
            });
            handle();
        }
    });

    const int rc = app.exec();
    if (g_restartRequested) {
        server.close(); // zwolnij blokade jednej instancji przed startem nowej
        qunsetenv("QT_QPA_PLATFORM");
        QProcess::startDetached(QApplication::applicationFilePath(), {});
    }
    return rc;
}
