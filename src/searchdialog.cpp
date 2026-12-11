#include "searchdialog.h"
#include "vfs/vfs.h"
#include "remote.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFileIconProvider>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMimeDatabase>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent>

static const int kMaxResults = 50000;

// "*.txt; raport" -> {"*.txt", "*raport*"}: bez * i ? szukamy fragmentu nazwy
static QStringList parseMasks(const QString &text)
{
    QStringList out;
    for (QString m : text.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        m = m.trimmed();
        if (m.isEmpty())
            continue;
        if (!m.contains('*') && !m.contains('?') && !m.contains('['))
            m = '*' + m + '*';
        out << m;
    }
    if (out.isEmpty())
        out << QStringLiteral("*");
    return out;
}

// Czy plik zawiera tekst (bez wielkosci liter). Czyta kawalkami - duze pliki nie zajmuja pamieci.
static bool fileContains(const QString &path, const QString &needle, const std::atomic_bool *cancel)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QString lower = needle.toLower();
    const int overlap = needle.toUtf8().size() * 4; // znaki UTF-8 na granicy kawalkow
    QByteArray tail;
    while (!f.atEnd()) {
        if (cancel && *cancel)
            return false;
        const QByteArray chunk = tail + f.read(1 << 20);
        if (QString::fromUtf8(chunk).toLower().contains(lower))
            return true;
        tail = chunk.right(overlap);
    }
    return false;
}

SearchDialog::SearchDialog(const QString &startDir, bool includeHidden, QWidget *parent)
    : QDialog(parent)
    , m_hidden(includeHidden)
{
    setWindowTitle(tr("Szukaj plików"));
    setAttribute(Qt::WA_DeleteOnClose);

    m_name = new QLineEdit(this);
    m_name->setPlaceholderText(tr("nazwa albo maska, np. *.txt; raport"));
    m_name->setClearButtonEnabled(true);
    m_dir = new QLineEdit(this);
    m_text = new QLineEdit(this);
    m_text->setPlaceholderText(tr("(opcjonalnie) tylko pliki zawierające ten tekst"));
    m_text->setClearButtonEnabled(true);
    m_recursive = new QCheckBox(tr("Szukaj w podkatalogach"), this);
    m_recursive->setChecked(true);

    auto *form = new QFormLayout;
    form->addRow(tr("Szukaj:"), m_name);
    form->addRow(tr("W katalogu:"), m_dir);
    form->addRow(tr("Tekst w pliku:"), m_text);
    form->addRow(QString(), m_recursive);

    m_searchBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-find")), tr("Szukaj"), this);
    m_searchBtn->setDefault(true);
    m_stopBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("process-stop")), tr("Zatrzymaj"), this);
    auto *side = new QVBoxLayout;
    side->addWidget(m_searchBtn);
    side->addWidget(m_stopBtn);
    side->addStretch(1);
    auto *top = new QHBoxLayout;
    top->addLayout(form, 1);
    top->addLayout(side);

    m_results = new QTreeWidget(this);
    m_results->setHeaderLabels({tr("Nazwa"), tr("Lokalizacja")});
    m_results->setRootIsDecorated(false);
    m_results->setUniformRowHeights(true);
    m_results->setSortingEnabled(true);
    m_results->sortByColumn(-1, Qt::AscendingOrder); // kolejnosc znalezienia, dopoki ktos nie kliknie naglowka
    m_results->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_results->header()->resizeSection(0, 260);
    m_results->header()->setStretchLastSection(true);

    m_status = new QLabel(this);
    m_goBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("go-jump")), tr("Przejdź do pliku"), this);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    buttons->addButton(m_goBtn, QDialogButtonBox::ActionRole);
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(m_status, 1);
    bottom->addWidget(buttons);

    auto *lay = new QVBoxLayout(this);
    lay->addLayout(top);
    lay->addWidget(m_results, 1);
    lay->addLayout(bottom);

    connect(m_searchBtn, &QPushButton::clicked, this, &SearchDialog::start);
    connect(m_stopBtn, &QPushButton::clicked, this, &SearchDialog::stop);
    connect(m_goBtn, &QPushButton::clicked, this, &SearchDialog::goToCurrent);
    connect(buttons, &QDialogButtonBox::rejected, this, &SearchDialog::reject);
    for (QLineEdit *e : {m_name, m_dir, m_text})
        connect(e, &QLineEdit::returnPressed, this, &SearchDialog::start);
    connect(m_results, &QTreeWidget::itemActivated, this, &SearchDialog::goToCurrent);
    connect(m_results, &QTreeWidget::currentItemChanged, this, &SearchDialog::updateButtons);

    setStartDir(startDir);
    updateButtons();
    resize(720, 520);
    m_name->setFocus();
}

SearchDialog::~SearchDialog()
{
    stop();
}

void SearchDialog::setStartDir(const QString &dir)
{
    if (m_running)
        return;
    m_contextPath = dir;
    m_dir->setText(Vfs::displayPath(dir));
}

void SearchDialog::updateButtons()
{
    m_searchBtn->setEnabled(!m_running);
    m_stopBtn->setEnabled(m_running);
    m_goBtn->setEnabled(m_results->currentItem() != nullptr);
}

void SearchDialog::start()
{
    if (m_running)
        return;
    // Katalog: jak w pasku sciezki panelu ("serwer:/x", "local:/x", docker://..., wzgledny)
    const QString input = m_dir->text().trimmed();
    QString dir = input == Vfs::displayPath(m_contextPath) ? m_contextPath : Remote::fromInput(input, m_contextPath);
    if (Vfs::fsFor(dir)->isMounted() && !dir.startsWith('/'))
        dir = Vfs::join(m_contextPath, dir);
    const Vfs::FsPtr fs = Vfs::fsFor(dir);
    dir = fs->clean(dir);
    if (!fs->alive()) {
        m_status->setText(tr("Brak połączenia z maszyną zdalną."));
        return;
    }
    if (!fs->isDir(dir)) {
        m_status->setText(tr("Katalog nie istnieje: %1").arg(fs->displayPath(dir)));
        return;
    }

    m_results->clear();
    m_count = 0;
    m_pending.clear();
    m_running = true;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_status->setText(tr("Szukam..."));
    updateButtons();

    const QStringList masks = parseMasks(m_name->text());
    const QString text = m_text->text();
    const bool recursive = m_recursive->isChecked();

    if (fs->isMounted() && !fs->isNetwork()) {
        startLocal(dir, masks, text, recursive);
        return;
    }
    if (!fs->hasShell()) {
        if (!text.isEmpty()) {
            m_running = false;
            updateButtons();
            m_status->setText(tr("Szukanie tekstu w plikach nie działa w %1 - tylko po nazwie.").arg(fs->title()));
            return;
        }
        startWalk(dir, masks, recursive);
        return;
    }

    // Maszyna zdalna albo kontener: find (i grep) tam, gdzie sa pliki - szybko i bez sshfs
    QStringList names;
    for (const QString &m : masks)
        names << QStringLiteral("-iname %1").arg(Remote::shellQuote(m));
    QString script = QStringLiteral("find %1 -mindepth 1").arg(Remote::shellQuote(fs->nativePath(dir)));
    if (!recursive)
        script += QStringLiteral(" -maxdepth 1");
    if (!m_hidden)
        script += QStringLiteral(" \\( -name '.*' -prune \\) -o");
    script += QStringLiteral(" \\( %1 \\)").arg(names.join(QStringLiteral(" -o ")));
    if (text.isEmpty())
        script += QStringLiteral(" -print");
    else
        script += QStringLiteral(" -type f -exec grep -l -i -F -e %1 {} +").arg(Remote::shellQuote(text));
    script += QStringLiteral(" 2>/dev/null; true");

    const Vfs::Command cmd = fs->shellCommand(script);
    startCommand(cmd.program, cmd.args, [fs](const QString &p) { return fs->panelPath(p); });
}

void SearchDialog::startLocal(const QString &dir, const QStringList &masks, const QString &text, bool recursive)
{
    QVector<QRegularExpression> res;
    for (const QString &m : masks)
        res << QRegularExpression(QRegularExpression::wildcardToRegularExpression(m),
                                  QRegularExpression::CaseInsensitiveOption);
    const auto cancel = m_cancel;
    const bool hidden = m_hidden;
    // W osobnym watku; okno czeka na niego przed zamknieciem, wiec "this" jest bezpieczne
    m_future = QtConcurrent::run([this, dir, res, text, recursive, hidden, cancel]() {
        QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System;
        if (hidden)
            filters |= QDir::Hidden;
        QDirIterator it(dir, filters, recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
        QStringList batch;
        QElapsedTimer timer;
        timer.start();
        auto flush = [&]() {
            if (batch.isEmpty())
                return;
            const QStringList b = batch;
            batch.clear();
            QMetaObject::invokeMethod(this, [this, b]() { addResults(b); }, Qt::QueuedConnection);
        };
        while (it.hasNext() && !*cancel) {
            const QString path = it.next();
            const QString name = it.fileName();
            bool match = false;
            for (const QRegularExpression &re : res)
                match = match || re.match(name).hasMatch();
            if (!match)
                continue;
            if (!text.isEmpty()) {
                const QFileInfo fi = it.fileInfo();
                if (!fi.isFile() || !fileContains(path, text, cancel.get()))
                    continue;
            }
            batch << path;
            if (batch.size() >= 500 || timer.elapsed() > 150) {
                flush();
                timer.restart();
            }
        }
        flush();
        QMetaObject::invokeMethod(this, [this]() { finished(); }, Qt::QueuedConnection);
    });
}

void SearchDialog::startWalk(const QString &dir, const QStringList &masks, bool recursive)
{
    QVector<QRegularExpression> res;
    for (const QString &m : masks)
        res << QRegularExpression(QRegularExpression::wildcardToRegularExpression(m),
                                  QRegularExpression::CaseInsensitiveOption);
    const auto cancel = m_cancel;
    const bool hidden = m_hidden;
    const Vfs::FsPtr fs = Vfs::fsFor(dir);
    m_future = QtConcurrent::run([this, fs, dir, res, recursive, hidden, cancel]() {
        QStringList batch;
        QStringList queue{dir};
        while (!queue.isEmpty() && !*cancel) {
            const QString d = queue.takeFirst();
            QVector<Vfs::Entry> entries;
            if (!fs->list(d, hidden, &entries, nullptr))
                continue;
            for (const Vfs::Entry &e : entries) {
                const QString path = fs->join(d, e.name);
                if (e.dir && recursive && !e.link)
                    queue << path;
                for (const QRegularExpression &re : res) {
                    if (re.match(e.name).hasMatch()) {
                        batch << path;
                        break;
                    }
                }
            }
            if (batch.size() >= 500) {
                const QStringList b = batch;
                batch.clear();
                QMetaObject::invokeMethod(this, [this, b]() { addResults(b); }, Qt::QueuedConnection);
            }
        }
        QMetaObject::invokeMethod(this, [this, batch]() { addResults(batch); finished(); }, Qt::QueuedConnection);
    });
}

void SearchDialog::startCommand(const QString &program, const QStringList &args,
                                std::function<QString(const QString &)> map)
{
    m_proc = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("SSH_ASKPASS")); // bez okienek z haslem w tle
    env.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("never"));
    m_proc->setProcessEnvironment(env);
    QProcess *p = m_proc;
    connect(p, &QProcess::readyReadStandardOutput, this, [this, p, map]() {
        m_pending += p->readAllStandardOutput();
        const int last = m_pending.lastIndexOf('\n');
        if (last < 0)
            return;
        QStringList batch;
        for (const QByteArray &line : m_pending.left(last).split('\n'))
            if (!line.isEmpty())
                batch << map(QString::fromUtf8(line));
        m_pending = m_pending.mid(last + 1);
        addResults(batch);
    });
    connect(p, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, [this, p](int code, QProcess::ExitStatus st) {
        if (p != m_proc)
            return;
        const QString err = QString::fromLocal8Bit(p->readAllStandardError()).trimmed();
        m_proc = nullptr;
        p->deleteLater();
        finished(st == QProcess::NormalExit && code == 0 ? QString() : err);
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, program](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || p != m_proc)
            return;
        m_proc = nullptr;
        p->deleteLater();
        finished(tr("Nie można uruchomić programu %1.").arg(program));
    });
    p->start(program, args);
}

void SearchDialog::addResults(const QStringList &paths)
{
    if (!m_running)
        return;
    static QMimeDatabase mimeDb;
    static QFileIconProvider iconProvider;
    m_results->setUpdatesEnabled(false);
    for (const QString &p : paths) {
        if (m_count >= kMaxResults) {
            stop();
            m_status->setText(tr("Zatrzymano po %1 wynikach - zawęź wyszukiwanie.").arg(kMaxResults));
            break;
        }
        auto *item = new QTreeWidgetItem;
        const QString name = Vfs::fileName(p);
        item->setText(0, name);
        item->setText(1, Vfs::displayPath(Vfs::parentOf(p)));
        item->setData(0, Qt::UserRole, p);
        item->setToolTip(1, item->text(1));
        // Ikona: lokalnie wiemy, czy to katalog; zdalnie - po rozszerzeniu (bez pytan przez siec)
        const Vfs::FsPtr fs = Vfs::fsFor(p);
        if (fs->isMounted() && !fs->isNetwork() && QFileInfo(p).isDir())
            item->setIcon(0, iconProvider.icon(QFileIconProvider::Folder));
        else {
            const QMimeType mt = mimeDb.mimeTypeForFile(name, QMimeDatabase::MatchExtension);
            item->setIcon(0, QIcon::fromTheme(mt.iconName(), QIcon::fromTheme(mt.genericIconName(),
                                              iconProvider.icon(QFileIconProvider::File))));
        }
        m_results->addTopLevelItem(item);
        ++m_count;
    }
    m_results->setUpdatesEnabled(true);
    if (m_running)
        m_status->setText(tr("Szukam... znaleziono %1").arg(m_count));
    if (!m_results->currentItem() && m_results->topLevelItemCount() > 0)
        m_results->setCurrentItem(m_results->topLevelItem(0));
}

void SearchDialog::finished(const QString &error)
{
    if (!m_running)
        return;
    m_running = false;
    m_pending.clear();
    if (!error.isEmpty())
        m_status->setText(tr("Błąd: %1").arg(error));
    else
        m_status->setText(m_count == 0 ? tr("Nic nie znaleziono.") : tr("Znaleziono: %1").arg(m_count));
    updateButtons();
    if (m_count > 0)
        m_results->setFocus();
}

void SearchDialog::stop()
{
    if (m_cancel)
        *m_cancel = true;
    if (m_future.isRunning())
        m_future.waitForFinished();
    if (m_proc) {
        QProcess *p = m_proc;
        m_proc = nullptr;
        p->disconnect(this);
        p->kill();
        p->waitForFinished(2000);
        p->deleteLater();
    }
    if (m_running) {
        m_running = false;
        m_status->setText(tr("Zatrzymano. Znaleziono: %1").arg(m_count));
    }
    if (m_searchBtn)
        updateButtons();
}

void SearchDialog::goToCurrent()
{
    QTreeWidgetItem *item = m_results->currentItem();
    if (!item)
        return;
    emit goToRequested(item->data(0, Qt::UserRole).toString());
    close();
}

void SearchDialog::closeEvent(QCloseEvent *event)
{
    stop();
    QDialog::closeEvent(event);
}

void SearchDialog::reject()
{
    // Esc w trakcie szukania najpierw zatrzymuje, drugi Esc zamyka
    if (m_running) {
        stop();
        return;
    }
    QDialog::reject();
}
