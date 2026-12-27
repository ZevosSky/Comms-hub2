/**
 * @file Downloads.h
 * @brief Where downloads go: the Downloads folder under a unique safe name, or wherever the user picks.
 *        Port of electron/downloads.js.
 */
#pragma once

#include "core/RateLimiter.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class QFileDialog;
class QWidget;

namespace hub
{

/** "name.ext", else "name (1).ext", "name (2).ext", ...: the first that `isTaken` turns down. Empty when none is free. */
QString uniqueDownloadPath(const QString& folder, const QString& fileName, const std::function<bool(const QString&)>& isTaken);

/** Shows a file in the system's file manager. Never opens the file itself. `context` owns the wait for the answer. */
void revealInFolder(const QString& path, QObject* context);

class Downloads : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    ~Downloads() override;

    void setFolder(const QString& folder) { m_folder = folder; } ///< Empty: the user's Downloads folder.

    /**
     * Path for a new download of `page`, or empty to refuse it. With `ask` a Save As box opens and this call returns
     * only when it closes; the page may be gone by then, and the path is empty in that case.
     */
    QString choosePath(QObject* page, const QString& serviceId, const QString& suggestedName, bool ask, QWidget* parent);
    void finished(const QString& path);
    void cancelDialog(); ///< Closes an open Save As box; choosePath() then returns an empty path.

private:
    QString folder() const;

    QString m_folder;
    QHash<QString, QPointer<QObject>> m_reserved; ///< Names promised to downloads that have not created their file yet.
    QPointer<QFileDialog> m_dialog;
    bool m_cancelled = false; ///< cancelDialog() closed it, whatever the box says: Windows' own can report a yes then.
    RateLimiter m_starts { 30, 60000 };
};

} // namespace hub
