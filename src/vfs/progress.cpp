#include "progress.h"

#include <QApplication>
#include <QProgressDialog>

void DialogProgress::setLabel(const QString &text)
{
    m_dialog->setLabelText(text);
    QApplication::processEvents();
}

bool DialogProgress::isCanceled() const
{
    return m_dialog->wasCanceled();
}

void DialogProgress::poll()
{
    QApplication::processEvents();
}
