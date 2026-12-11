#pragma once

#include <QDialog>
#include <QFuture>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

class QCheckBox;
class QLabel;
class QLineEdit;
class QProcess;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

// Wyszukiwanie plikow (Ctrl+F): nazwa/maska ("*.txt; raport"), opcjonalnie tekst w pliku,
// domyslnie w podkatalogach. Dziala lokalnie, na maszynie zdalnej (find na niej) i w kontenerach.
class SearchDialog : public QDialog
{
    Q_OBJECT
public:
    SearchDialog(const QString &startDir, bool includeHidden, QWidget *parent = nullptr);
    ~SearchDialog() override;

    void setStartDir(const QString &dir);

signals:
    // Przejdz w panelu do znalezionego pliku (sciezka w formacie panelu)
    void goToRequested(const QString &path);

protected:
    void closeEvent(QCloseEvent *event) override;
    void reject() override;

private:
    void start();
    void stop();
    void finished(const QString &error = QString());
    void addResults(const QStringList &paths);
    void goToCurrent();
    void updateButtons();

    void startLocal(const QString &dir, const QStringList &masks, const QString &text, bool recursive);
    // Bez powloki (np. archiwum): przegladanie katalogow przez FileSystem::list(), tylko nazwy
    void startWalk(const QString &dir, const QStringList &masks, bool recursive);
    void startCommand(const QString &program, const QStringList &args, std::function<QString(const QString &)> map);

    QString m_contextPath; // katalog panelu - kontekst dla wpisanych sciezek
    bool m_hidden;

    QLineEdit *m_name;
    QLineEdit *m_dir;
    QLineEdit *m_text;
    QCheckBox *m_recursive;
    QPushButton *m_searchBtn;
    QPushButton *m_stopBtn;
    QPushButton *m_goBtn;
    QTreeWidget *m_results;
    QLabel *m_status;

    bool m_running = false;
    int m_count = 0;
    std::shared_ptr<std::atomic_bool> m_cancel;
    QFuture<void> m_future;
    QProcess *m_proc = nullptr;
    QByteArray m_pending; // niepelna linia z wyjscia find
};
