/**
 * @file LinkOpener.cpp
 * @brief Applies url::classifyExternal, then the limits, then asks when needed.
 */
#include "app/LinkOpener.h"

#include "app/MonotonicClock.h"
#include "app/Prompts.h"
#include "core/UrlPolicy.h"

#include <QDesktopServices>

using namespace Qt::StringLiterals;

namespace hub
{

LinkOpener::LinkOpener(Prompts& prompts, Launch launch, QObject* parent)
    : QObject(parent), m_prompts(prompts), m_launch(std::move(launch))
{
    if (!m_launch) { m_launch = [](const QUrl& url) { return QDesktopServices::openUrl(url); }; }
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
        if (!m_opens.take(context.source, now)) { return Outcome::Dropped; }
        return m_launch(verdict.url) ? Outcome::Opened : Outcome::Failed;
    }

    if (m_asking || !m_questions.take(context.source, now)) { return Outcome::Dropped; }
    m_asking = true;
    Question question;
    question.icon = verdict.appName.isEmpty() ? QMessageBox::Warning : QMessageBox::Question;
    question.title = u"Open link"_s;
    question.text = verdict.appName.isEmpty() ? u"Open this link in another app?"_s : u"Open %1?"_s.arg(verdict.appName);
    question.detail = u"%1 wants to open:\n%2"_s.arg(context.appName.isEmpty() ? u"Comms Hub"_s : context.appName,
                                                     verdict.url.toString(QUrl::FullyEncoded).left(300));
    question.buttons = { u"Open"_s, u"Cancel"_s };
    question.safeButton = 1;
    m_prompts.ask(context.parent, question, this, [this, target = verdict.url](const Answer& answer)
    {
        m_asking = false;
        if (answer.button == 0) { m_launch(target); }
    });
    return Outcome::Asking;
}

} // namespace hub
