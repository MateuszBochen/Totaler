#pragma once

#include <QString>

#include <atomic>

class QProgressDialog;

namespace FileOps {

// Kopiuje plik/katalog (rekurencyjnie) z src do dst (pelna sciezka docelowa).
bool copyPath(const QString &src, const QString &dst, QProgressDialog *progress);
// Przenosi: najpierw rename(), a gdy sie nie da (inny dysk) - kopiuj + usun.
bool movePath(const QString &src, const QString &dst, QProgressDialog *progress);
// Usuwa trwale (rekurencyjnie, bez podazania za dowiazaniami).
bool removePath(const QString &path);
// Laczny rozmiar pliku/katalogu (rekurencyjnie, bez dowiazan).
qint64 totalSize(const QString &path, qint64 *fileCount = nullptr, const std::atomic_bool *cancel = nullptr);
// "plik (kopia).txt", "plik (kopia 2).txt" ... - pierwsza wolna nazwa.
QString uniqueCopyName(const QString &path);

}
