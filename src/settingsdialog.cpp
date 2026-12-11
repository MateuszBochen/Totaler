#include "settingsdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLocale>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

AppSettings AppSettings::load()
{
    QSettings s(QStringLiteral("totaler"), QStringLiteral("Totaler"));
    AppSettings a;
    a.defaultSize = s.value("defaultSize", a.defaultSize).toSize();
    a.rememberGeometry = s.value("rememberGeometry", a.rememberGeometry).toBool();
    a.multipleWindows = s.value("multipleWindows", a.multipleWindows).toBool();
    a.opacity = qBound(30, s.value("opacity", a.opacity).toInt(), 100);
    a.showHidden = s.value("showHidden", a.showHidden).toBool();
    a.fileManagerService = s.value("fileManagerService", a.fileManagerService).toBool();
    a.language = s.value("language", a.language).toString();
    return a;
}

void AppSettings::save() const
{
    QSettings s(QStringLiteral("totaler"), QStringLiteral("Totaler"));
    s.setValue("defaultSize", defaultSize);
    s.setValue("rememberGeometry", rememberGeometry);
    s.setValue("multipleWindows", multipleWindows);
    s.setValue("opacity", opacity);
    s.setValue("showHidden", showHidden);
    s.setValue("fileManagerService", fileManagerService);
    s.setValue("language", language);
}

QList<QPair<QString, QString>> AppSettings::languages()
{
    return {{QStringLiteral("pl"), QStringLiteral("Polski")},
            {QStringLiteral("en"), QStringLiteral("English")},
            {QStringLiteral("zh_CN"), QStringLiteral("中文（简体）")}};
}

QString AppSettings::effectiveLanguage(const QString &setting)
{
    if (!setting.isEmpty())
        return setting;
    const QString sys = QLocale::system().name(); // np. pl_PL, zh_CN, de_DE
    for (const auto &l : languages())
        if (sys == l.first || sys.section('_', 0, 0) == l.first.section('_', 0, 0))
            return l.first;
    return QStringLiteral("en");
}

SettingsDialog::SettingsDialog(const AppSettings &cur, QWidget *window)
    : QDialog(window)
    , m_window(window)
    , m_originalOpacity(cur.opacity)
{
    setWindowTitle(tr("Ustawienia"));

    // --- Okno ---
    auto *winBox = new QGroupBox(tr("Okno"), this);
    m_width = new QSpinBox(winBox);
    m_width->setRange(400, 7680);
    m_width->setSuffix(QStringLiteral(" px"));
    m_width->setValue(cur.defaultSize.width());
    m_height = new QSpinBox(winBox);
    m_height->setRange(300, 4320);
    m_height->setSuffix(QStringLiteral(" px"));
    m_height->setValue(cur.defaultSize.height());
    auto *useCurrent = new QPushButton(tr("Użyj obecnego"), winBox);
    connect(useCurrent, &QPushButton::clicked, this, [this]() {
        m_width->setValue(m_window->width());
        m_height->setValue(m_window->height());
    });
    auto *sizeRow = new QHBoxLayout;
    sizeRow->addWidget(m_width);
    sizeRow->addWidget(new QLabel(QStringLiteral("×"), winBox));
    sizeRow->addWidget(m_height);
    sizeRow->addWidget(useCurrent);

    m_remember = new QCheckBox(tr("Zapamiętuj ostatni rozmiar i położenie okna"), winBox);
    m_remember->setChecked(cur.rememberGeometry);
    m_remember->setToolTip(tr("Wyłączone: program zawsze startuje z domyślnym rozmiarem."));

    m_multi = new QCheckBox(tr("Pozwalaj na wiele okien"), winBox);
    m_multi->setChecked(cur.multipleWindows);
    m_multi->setToolTip(tr("Zaznaczone: każde uruchomienie (ikona, menu, otwarcie folderu) otwiera nowe okno.\n"
                           "Odznaczone: jedno okno - kolejne uruchomienia przełączają do niego."));

    m_opacity = new QSlider(Qt::Horizontal, winBox);
    m_opacity->setRange(30, 100);
    m_opacity->setValue(cur.opacity);
    m_opacityLabel = new QLabel(winBox);
    m_opacityLabel->setMinimumWidth(40);
    auto *opRow = new QHBoxLayout;
    opRow->addWidget(m_opacity, 1);
    opRow->addWidget(m_opacityLabel);
    connect(m_opacity, &QSlider::valueChanged, this, [this](int v) {
        updateOpacityLabel();
        m_window->setWindowOpacity(v / 100.0); // podglad na zywo
    });
    updateOpacityLabel();

    auto *winForm = new QFormLayout(winBox);
    winForm->addRow(tr("Domyślny rozmiar:"), sizeRow);
    winForm->addRow(QString(), m_remember);
    winForm->addRow(QString(), m_multi);
    winForm->addRow(tr("Nieprzezroczystość:"), opRow);
    if (QGuiApplication::platformName() == QLatin1String("wayland")) {
        auto *note = new QLabel(tr("<small>Na Wayland przezroczystość zadziała po ponownym uruchomieniu "
                                   "(program przełączy się na XWayland).</small>"), winBox);
        note->setWordWrap(true);
        winForm->addRow(QString(), note);
    }

    // --- Jezyk ---
    m_language = new QComboBox(winBox);
    m_language->addItem(tr("Język systemu"), QString());
    for (const auto &l : AppSettings::languages())
        m_language->addItem(l.second, l.first);
    m_language->setCurrentIndex(qMax(0, m_language->findData(cur.language)));
    winForm->insertRow(0, tr("Język:"), m_language);

    // --- Pliki ---
    auto *filesBox = new QGroupBox(tr("Pliki"), this);
    m_hidden = new QCheckBox(tr("Pokaż ukryte pliki (Ctrl+H)"), filesBox);
    m_hidden->setChecked(cur.showHidden);
    auto *filesLay = new QVBoxLayout(filesBox);
    filesLay->addWidget(m_hidden);
    m_fmService = new QCheckBox(tr("„Pokaż w folderze” z innych programów otwiera Totaler"), filesBox);
    m_fmService->setToolTip(tr("Przeglądarki, Thunderbird, Steam itd. otworzą folder w Totalerze zamiast w Dolphinie.\n"
                               "Jeśli otwarte jest okno Dolphina, pierwszeństwo ma Dolphin, dopóki go nie zamkniesz."));
    m_fmService->setChecked(cur.fileManagerService);
    filesLay->addWidget(m_fmService);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(this, &QDialog::rejected, this, [this]() {
        m_window->setWindowOpacity(m_originalOpacity / 100.0); // anuluj podglad
    });

    auto *lay = new QVBoxLayout(this);
    lay->addWidget(winBox);
    lay->addWidget(filesBox);
    lay->addStretch(1);
    lay->addWidget(buttons);
    resize(460, sizeHint().height());
}

void SettingsDialog::updateOpacityLabel()
{
    m_opacityLabel->setText(QStringLiteral("%1%").arg(m_opacity->value()));
}

AppSettings SettingsDialog::result() const
{
    AppSettings a;
    a.defaultSize = QSize(m_width->value(), m_height->value());
    a.rememberGeometry = m_remember->isChecked();
    a.multipleWindows = m_multi->isChecked();
    a.opacity = m_opacity->value();
    a.showHidden = m_hidden->isChecked();
    a.fileManagerService = m_fmService->isChecked();
    a.language = m_language->currentData().toString();
    return a;
}
