/**
 * @file Downloads.cpp
 * @brief Unique names, the Save As box, and showing a finished file in its folder.
 */
#include "app/Downloads.h"

#include "app/MonotonicClock.h"
#include "core/UrlPolicy.h"
#include "ui/Words.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** Windows and most Linux desktops treat names that differ only in case as confusing at best, equal at worst. */
QString fold(const QString& path)
{
    return path.toLower();
}

} // namespace

QString uniqueDownloadPath(const QString& folder, const QString& fileName, const std::function<bool(const QString&)>& isTaken)
{
    static const QRegularExpression doubleExtension(u"\\.tar\\.(?:gz|bz2|xz|zst)$"_s, QRegularExpression::CaseInsensitiveOption);
    qsizetype dot = doubleExtension.match(fileName).capturedStart();
    if (dot < 0) { dot = fileName.lastIndexOf(u'.'); }
    // A leading dot starts a hidden file's name, not its extension.
    if (dot <= 0) { dot = fileName.size(); }
    const QString stem = fileName.first(dot);
    const QString extension = fileName.sliced(dot);
    for (int index = 0; index < 10000; ++index)
    {
        const QString name = index == 0 ? fileName : stem + u" ("_s + QString::number(index) + u')' + extension;
        const QString path = folder + u'/' + name;
        if (!isTaken(path)) { return path; }
    }
    return {};
}

Downloads::~Downloads()
{
    delete m_dialog.data();
}

QString Downloads::folder() const
{
    if (!m_folder.isEmpty()) { return m_folder; }
    const QString standard = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    // A desktop without a Downloads folder names the home folder. Programs read their settings there.
    return standard.isEmpty() || QDir(standard) == QDir::home() ? QDir::home().filePath(u"Downloads"_s) : standard;
}

QString Downloads::choosePath(QObject* page, const Source& source, const QString& suggestedName, bool ask, QWidget* parent, QString* problem)
{
    const auto refuse = [problem](const QString& why) { if (problem) { *problem = why; } return QString(); };
    if (!page) { return {}; }
    if (!m_starts.take(source.serviceId, monotonicMs())) { return refuse(u"Too many started at once. Try again in a moment."_s); }

    const QString target = folder();
    const QString notWritable = words::downloadProblem(DownloadProblem::NotWritable);
    if (!QDir().mkpath(target)) { return refuse(notWritable); }
    // The engine has done this already. It is repeated because a path from a page must never depend on one check.
    const QString name = url::safeFileName(suggestedName);
    // A symlink counts as taken even when it points nowhere: writing through it would leave the folder.
    const QString free = uniqueDownloadPath(target, name, [this](const QString& path)
    {
        const QFileInfo info(path);
        return m_reserved.contains(fold(path)) || info.exists() || info.isSymLink();
    });
    if (free.isEmpty()) { return refuse(u"The folder has too many files of that name."_s); }

    QString chosen = free;
    // One box at a time. A download that starts meanwhile goes to the folder, and its notification says where it is.
    if (ask && !m_dialog)
    {
        const QPointer<QObject> stillThere(page);
        const QPointer<Downloads> self(this);
        const QPointer<QFileDialog> dialog(new QFileDialog(parent, u"Save download from %1"_s.arg(source.appName)));
        m_dialog = dialog;
        dialog->setAcceptMode(QFileDialog::AcceptSave);
        dialog->setFileMode(QFileDialog::AnyFile);
        dialog->setDirectory(target);
        dialog->selectFile(QFileInfo(free).fileName());
        m_cancelled = false;
        const bool accepted = dialog->exec() == QDialog::Accepted && self && !m_cancelled;
        // While the box was open the page, its window or the whole app may have gone.
        if (!dialog) { return {}; }
        const QStringList files = accepted ? dialog->selectedFiles() : QStringList();
        delete dialog.data();
        if (!self || !stillThere || files.isEmpty()) { return {}; }
        chosen = files.constFirst();
    }
#ifndef Q_OS_WIN // On folders of Windows "read-only" only says that they have a picture of their own.
    if (!QFileInfo(QFileInfo(chosen).path()).isWritable()) { return refuse(notWritable); }
#endif
    m_reserved.insert(fold(chosen));
    return chosen;
}

void Downloads::finished(const QString& path)
{
    m_reserved.remove(fold(path));
}

void Downloads::cancelDialog()
{
    m_cancelled = true;
    if (m_dialog) { m_dialog->reject(); }
}

void revealInFolder(const QString& path, QObject* context)
{
    const QFileInfo info(path);
    if (!info.exists()) { return; }
#if defined(Q_OS_WIN)
    Q_UNUSED(context)
    // A shell call with an item list: there is no command line whose quoting a file name could break.
    const std::wstring native = QDir::toNativeSeparators(info.absoluteFilePath()).toStdWString();
    if (PIDLIST_ABSOLUTE item = ::ILCreateFromPathW(native.c_str()))
    {
        ::SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
        ::ILFree(item);
    }
#else
#if defined(COMMSHUB_DBUS)
    QDBusMessage call = QDBusMessage::createMethodCall(u"org.freedesktop.FileManager1"_s, u"/org/freedesktop/FileManager1"_s,
                                                       u"org.freedesktop.FileManager1"_s, u"ShowItems"_s);
    call << QStringList { QUrl::fromLocalFile(info.absoluteFilePath()).toString(QUrl::FullyEncoded) } << QString();
    // Only the presence of a file manager is checked; it is started on demand and may take its time.
    const QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected())
    {
        auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call, 5000), context);
        QObject::connect(watcher, &QDBusPendingCallWatcher::finished, watcher, [watcher, folder = info.absolutePath()]()
        {
            if (watcher->isError()) { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); }
            watcher->deleteLater();
        });
        return;
    }
#else
    Q_UNUSED(context)
#endif
    QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
#endif
}

} // namespace hub
