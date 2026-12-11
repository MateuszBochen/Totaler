#pragma once

#include <QDialog>
#include <QSize>

class QSpinBox;
class QSlider;
class QLabel;
class QCheckBox;
class QComboBox;

struct AppSettings
{
    QSize defaultSize = QSize(1200, 750);
    bool rememberGeometry = true;
    bool multipleWindows = true; // kazde uruchomienie = nowe okno
    int opacity = 100; // procent
    bool showHidden = false;
    bool fileManagerService = true; // "Pokaz w folderze" z przegladarek itd. otwiera Totaler
    QString language;               // "" = jezyk systemu, "pl", "en", "zh_CN"

    static AppSettings load();
    void save() const;
    // Jezyki interfejsu: kod -> nazwa w tym jezyku (polski jest jezykiem zrodlowym)
    static QList<QPair<QString, QString>> languages();
    // Jezyk do zaladowania: wybrany albo systemowy, a gdy systemowego nie ma - angielski
    static QString effectiveLanguage(const QString &setting);
};

class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    SettingsDialog(const AppSettings &current, QWidget *window);
    AppSettings result() const;

private:
    void updateOpacityLabel();

    QWidget *m_window;
    int m_originalOpacity;
    QSpinBox *m_width;
    QSpinBox *m_height;
    QCheckBox *m_remember;
    QCheckBox *m_multi;
    QSlider *m_opacity;
    QLabel *m_opacityLabel;
    QCheckBox *m_hidden;
    QCheckBox *m_fmService;
    QComboBox *m_language;
};
