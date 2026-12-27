/**
 * @file HubAppLeaving.cpp
 * @brief Quitting, closing a pop-out, hiding, removing and clearing an app: one question first when something would be lost.
 *
 * Only what the user asks for comes through here. The end of the session, a signal and a page that closes its own window
 * never ask. A page that does not answer in time is no reason to ask either.
 */
#include "app/HubApp.h"

#include "app/Downloads.h"
#include "app/Notifier.h"
#include "app/PermissionBroker.h"
#include "app/Prompts.h"
#include "core/ConfigStore.h"
#include "ui/Format.h"
#include "ui/Words.h"

#include <algorithm>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int LeaveAnswerMs = 600;
constexpr int AnswerBackstopMs = 500;
constexpr qsizetype MaxReasons = 4;

QString shown(const QString& name)
{
    return format::singleLine(name, 80);
}

} // namespace

// ---------------------------------------------------------------------------------------------------- what is at stake

QList<WebView*> HubApp::pagesOf(const QString& serviceId) const
{
    QList<WebView*> pages;
    if (WebView* own = m_manager->view(serviceId)) { pages.append(own); }
    for (const Popup& popup : m_popups) { if (popup.serviceId == serviceId && popup.view) { pages.append(popup.view); } }
    return pages;
}

qsizetype HubApp::downloadsOf(const QStringList& serviceIds) const
{
    return std::count_if(m_running.cbegin(), m_running.cend(), [&](const Download& one) { return serviceIds.contains(one.serviceId); });
}

qsizetype HubApp::downloadsLost(const QStringList& serviceIds) const
{
    return m_engine->reportsOrphanedDownloads() ? 0 : downloadsOf(serviceIds);
}

QStringList HubApp::sharingProfile(const QString& serviceId) const
{
    const QString profile = profileOf(serviceId);
    QStringList ids;
    for (const Service& one : m_config->config().services) { if (profileOf(one.id) == profile) { ids.append(one.id); } }
    return ids;
}

Protection HubApp::heldBy(const GuestState& guest)
{
    if (!guest.answered) { return Protection::None; }
    return guest.captures > 0 ? Protection::Capture : guest.draft ? Protection::Draft
        : guest.vetoesUnload  ? Protection::UnloadVeto : Protection::None;
}

void HubApp::askPages(const QList<WebView*>& pages, int answerMs, std::function<void(const QList<Asked>&)> done)
{
    struct Round
    {
        QList<Asked> pages;
        qsizetype missing = 0;
        std::function<void(const QList<Asked>&)> done; ///< Empty once it has run.
    };
    const auto round = std::make_shared<Round>(Round { {}, pages.size(), std::move(done) });
    for (WebView* page : pages) { round->pages.append({ page, serviceIdFor(*page) }); }
    const auto finish = [self = QPointer<HubApp>(this), round]()
    {
        const auto run = std::exchange(round->done, nullptr);
        if (run && self && !self->m_closing) { run(round->pages); }
    };
    if (pages.isEmpty()) { finish(); return; }
    for (qsizetype index = 0; index < pages.size(); ++index)
    {
        // Some answer at once, but only the last answer lets anything happen to a page.
        pages.at(index)->queryGuestState(true, answerMs, [round, finish, index](const GuestState& guest)
        {
            round->pages[index].guest = guest;
            if (--round->missing == 0) { finish(); }
        });
    }
    // A page that is closed meanwhile never answers at all.
    QTimer::singleShot(answerMs + AnswerBackstopMs, this, finish);
}

// ---------------------------------------------------------------------------------------------------------- the question

void HubApp::askIfBusy(const Leaving& leaving)
{
    if (const auto known = m_leaving.find(leaving.key); known != m_leaving.end())
    {
        // Asked for a second time: the question that is open comes forward.
        const QPointer<Box> box = known->second;
        if (!box) { return; }
        if (!leaving.window && !hostWindow()) { reveal(); }
        if (box) { box->raise(); box->activateWindow(); }
        return;
    }
    m_leaving.try_emplace(leaving.key);
    askPages(leaving.pages, LeaveAnswerMs, [this, leaving, inWindow = !leaving.window.isNull()](const QList<Asked>& pages)
    {
        QStringList reasons;
        for (const Protection why : { Protection::Capture, Protection::Draft, Protection::UnloadVeto })
        {
            for (const Asked& one : pages)
            {
                const Service* owner = service(one.serviceId);
                if (one.page && owner && heldBy(one.guest) == why) { reasons.append(words::holds(owner->name, why)); }
            }
        }
        reasons.removeDuplicates(); // An app and its window may say the same.
        if (reasons.size() > MaxReasons) { reasons = reasons.first(MaxReasons - 1) << u"More apps hold something."_s; }
        if (leaving.downloads > 0) { reasons.append(words::downloading(leaving.downloads)); }
        reasons = leaving.details + reasons;

        if (reasons.isEmpty() || (inWindow && !leaving.window))
        {
            m_leaving.erase(leaving.key);
            leaving.then();
            return;
        }
        // The question needs a window that can be seen. There may be none: folded dock, hidden in the tray, minimised.
        QWidget* parent = leaving.window;
        if (parent)
        {
            parent->setWindowState(parent->windowState() & ~Qt::WindowMinimized);
            parent->raise();
            parent->activateWindow();
        }
        else
        {
            if (!hostWindow()) { reveal(); }
            parent = hostWindow();
        }
        Question question;
        question.title = u"Comms Hub"_s;
        question.text = leaving.question;
        question.detail = reasons.join(u'\n');
        question.buttons = { leaving.button, u"Cancel"_s };
        question.safeButton = 1;
        question.byUser = true;
        const QPointer<Box> box = m_prompts->ask(parent, question, this, [this, leaving](const Answer& answer)
        {
            m_leaving.erase(leaving.key);
            if (answer.button == 0) { leaving.then(); }
        });
        if (box) { m_leaving[leaving.key] = box; }
    });
}

// ------------------------------------------------------------------------------------------------------------- leaving

void HubApp::quit()
{
    if (m_closing) { return; }
    QList<WebView*> pages;
    for (const Service& one : m_config->config().services) { pages.append(pagesOf(one.id)); }
    askIfBusy({ .question = u"Quit Comms Hub?"_s, .button = u"Quit"_s, .pages = pages, .downloads = m_running.size(), .then = [this]() { quitNow(); } });
}

void HubApp::quitNow()
{
    if (m_closing) { return; }
    // Windows' own Save As box runs a loop that does not end with Qt's.
    m_downloads->cancelDialog();
    emit quitRequested();
}

void HubApp::askToClose(PopupWindow& window)
{
    const QPointer<PopupWindow> wanted(&window);
    WebView* page = window.view();
    const auto fromHere = [page](const Download& one) { return one.source == page; };
    const bool lost = !m_engine->reportsOrphanedDownloads();
    // Service ids have no spaces.
    askIfBusy({ .key = u"window %1"_s.arg(reinterpret_cast<quintptr>(&window)), .question = u"Close this window?"_s, .button = u"Close"_s, .pages = { page },
                .downloads = lost ? std::count_if(m_running.cbegin(), m_running.cend(), fromHere) : 0, .window = wanted,
                // Queued: the answers may come at once, inside the event that Qt lets nobody close the window in.
                .then = [wanted]() { if (wanted) { QMetaObject::invokeMethod(wanted, &PopupWindow::closeNow, Qt::QueuedConnection); } } });
}

// ------------------------------------------------------------------------------------------------------------ clearing

void HubApp::clearData(const QString& id)
{
    // The user's own apps have "Remove" with their data for this.
    const Service* target = service(id);
    if (!target || !target->builtIn || m_clearing.contains(profileOf(id))) { return; }
    const QStringList ids = sharingProfile(id);
    QStringList others;
    QList<WebView*> pages;
    for (const QString& one : ids)
    {
        pages.append(pagesOf(one));
        if (one != id && service(one)->enabled) { others.append(shown(service(one)->name)); }
    }
    const QString name = shown(target->name);
    QStringList details { u"Everything that "_s + name + u" keeps on this computer is deleted: the sign-in, cookies and offline data. "
                          "Your account stays as it is."_s };
    if (others.size() == 1) { details.append(others.first() + u" uses the same sign-in and is signed out as well."_s); }
    else if (!others.isEmpty())
    {
        const QString last = others.takeLast();
        details.append(others.join(u", "_s) + u" and "_s + last + u" use the same sign-in and are signed out as well."_s);
    }
    askIfBusy({ .key = id, .question = u"Sign out of "_s + name + u" and clear its data?"_s, .button = u"Sign out and clear"_s, .details = details,
                .pages = pages, .downloads = downloadsOf(ids), .then = [this, id]() { clearNow(id); } });
}

void HubApp::clearNow(const QString& id)
{
    const Service* target = service(id);
    const QString profile = profileOf(id);
    if (!target || m_clearing.contains(profile)) { return; }
    const QString name = target->name;
    const QStringList ids = sharingProfile(id);
    m_clearing.insert(profile);
    for (const QString& one : ids)
    {
        closePopups(one);
        m_permissions->forget(one);
        m_throttle.forget(one);
        m_sleepAsked.remove(one);
        m_attention.remove(one);
        m_silence[one].told = true; // Signed out, as the user wanted.
        if (m_notifier) { m_notifier->forget(one); }
    }
    m_config->update([&](HubConfig& config) { for (const QString& one : ids) { config.permissions.remove(one); } });
    // None of them may open again before the old sign-in is gone, or it would live on in the new page.
    m_manager->lock(ids);
    updateAttention();

    m_engine->deleteProfileData(id, [self = QPointer<HubApp>(this), profile, ids, name](bool ok)
    {
        if (!self || self->m_closing) { return; }
        self->m_clearing.remove(profile);
        self->m_manager->unlock(ids);
        if (ok) { self->showStatus(u"Signed out of %1 and cleared its data."_s.arg(shown(name))); }
        else { self->showStatus(u"Some data of %1 could not be deleted. Comms Hub tries again at its next start."_s.arg(shown(name)), Tone::Error); }
    });
}

} // namespace hub
