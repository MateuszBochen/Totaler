#pragma once

#include <QDialog>
#include <QSize>

class QSpinBox;
class QSlider;
class QLabel;
class QCheckBox;

struct AppSettings
{
    QSize defaultSize = QSize(1200, 750);
    bool rememberGeometry = true;
    bool multipleWindows = true; // kazde uruchomienie = nowe okno
    int opacity = 100; // procent
    bool showHidden = false;
    bool fileManagerService = true; // "Pokaz w folderze" z przegladarek itd. otwiera Totaler

    static AppSettings load();
    void save() const;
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
};
