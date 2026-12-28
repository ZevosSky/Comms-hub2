/**
 * @file LinkOpener.cpp
 * @brief Applies url::classifyExternal, then the limits, then asks when needed.
 */
#include "app/LinkOpener.h"

#include "app/MonotonicClock.h"
#include "app/Prompts.h"
#include "core/UrlPolicy.h"

#include <QDesktopServices>
#include <QDir>

#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

QString tooMany() { return u"Too many links at once. Try again in a moment."_s; }

} // namespace

bool openOutside(const QUrl& url)
{
#ifdef Q_OS_LINUX
    // The engine opens the files of the profiles in a way that lets every program we start have them, some even for writing.
    for (const QString& open : QDir(u"/proc/self/fd"_s).entryList(QDir::Files | QDir::System))
    {
        if (const int number = open.toInt(); number > STDERR_FILENO) { ::fcntl(number, F_SETFD, FD_CLOEXEC); }
    }
#endif
    return QDesktopServices::openUrl(url);
}

LinkOpener::LinkOpener(Prompts& prompts, Launch launch, QObject* parent)
    : QObject(parent), m_prompts(prompts), m_launch(std::move(launch))
{
    if (!m_launch) { m_launch = openOutside; }
}

LinkOpener::Outcome LinkOpener::drop(const QString& message)
{
    if (m_notices.take(u"dropped"_s, monotonicMs())) { emit refused(message); }
    return Outcome::Dropped;
}

LinkOpener::Outcome LinkOpener::open(const QUrl& url, const Context& context)
{
    const url::ExternalVerdict verdict = url::classifyExternal(url);
    const qint64 now = monotonicMs();
    if (verdict.action == url::ExternalAction::Block)
    {
        // A page that opened an empty window asked for about:blank; that is not worth a message.
        if (url.scheme() != "about"_L1 && m_notices.take(u"blocked"_s, now))
        {
            const QString target = url.scheme().isEmpty() ? u"an invalid address"_s : u"\"%1:\""_s.arg(url.scheme().left(40));
            const bool isContent = url.scheme() == "blob"_L1 || url.scheme() == "data"_L1;
            emit refused(isContent ? u"Blocked a page that has no address of its own (%1)."_s.arg(target)
                                   : u"Blocked a link that tried to open %1 outside Comms Hub."_s.arg(target));
        }
        return Outcome::Blocked;
    }
    if (verdict.action == url::ExternalAction::Open)
    {
        if (!(context.clicked ? m_clicks : m_opens).take(context.source, now)) { return drop(tooMany()); }
        return m_launch(verdict.url) ? Outcome::Opened : Outcome::Failed;
    }

    if (m_asking) { return drop(u"Another link is waiting for your answer. Answer that question first."_s); }
    if (!m_questions.take(context.source, now)) { return drop(tooMany()); }
    m_asking = true;
    Question question;
    question.warning = verdict.appName.isEmpty();
    question.title = u"Open link"_s;
    question.text = u"%1 wants to open %2"_s.arg(context.appName.isEmpty() ? u"Comms Hub"_s : context.appName,
                                                verdict.appName.isEmpty() ? u"a link in another app"_s : verdict.appName);
    question.detail = verdict.url.toString(QUrl::FullyEncoded).left(300);
    question.buttons = { u"Cancel"_s, u"Open"_s };
    question.fromPage = true;
    m_prompts.ask(context.parent, question, this, [this, target = verdict.url](const Answer& answer)
    {
        m_asking = false;
        if (answer.button == 1) { m_launch(target); }
    });
    return Outcome::Asking;
}

} // namespace hub
