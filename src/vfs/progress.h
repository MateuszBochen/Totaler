#pragma once

#include <QString>

class QProgressDialog;

// Postep dlugiej operacji (kopiowanie, polecenie na maszynie zdalnej) niezalezny od widgetow:
// warstwa systemow plikow zna tylko ten interfejs, a nie QProgressDialog.
class Progress
{
public:
    virtual ~Progress() = default;
    virtual void setLabel(const QString &text) = 0;
    virtual bool isCanceled() const = 0;
    // Wywolywane w petlach oczekiwania - okno ma zyc (przetwarzanie zdarzen).
    virtual void poll() = 0;
};

// Postep pokazywany w QProgressDialog (watek GUI).
class DialogProgress : public Progress
{
public:
    explicit DialogProgress(QProgressDialog *dialog) : m_dialog(dialog) {}
    void setLabel(const QString &text) override;
    bool isCanceled() const override;
    void poll() override;

private:
    QProgressDialog *m_dialog;
};
