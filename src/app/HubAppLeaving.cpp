/**
 * @file HubAppLeaving.cpp
 * @brief Quitting, restarting, closing a pop-out, hiding, removing and clearing an app: one question first when something
 *        would be lost. The same before a form is sent for the second time.
 *
 * Only what the user asks for comes through here. The end of the session, a signal and a page that closes its own window
 * never ask. A page that does not answer in time is no reason to ask either, but what some of its frames have said is, and so is
 * what it has said before, and an open box of its own: it stands still behind that and can say nothing.
 */
#include "app/HubApp.h"

#include "app/Downloads.h"
#include "app/Notifier.h"
#include "app/PermissionBroker.h"
#include "app/Prompts.h"
#include "core/ConfigStore.h"
#include "ui/Format.h"
#include "ui/Words.h"

#include <QLoggingCategory>

#include <algorithm>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

Q_LOGGING_CATEGORY(lcLeaving, "commshub.leaving", QtWarningMsg)

constexpr int LeaveAnswerMs = 600;                          ///< Of silence.
constexpr int AnswerBackstopMs = 500;
constexpr qsizetype MaxReasons = 4;

QString shown(const QString& name)
{
    return format::singleLine(name, 80);
}

/** For Leaving::key. The ids of apps have no spaces. */
QString keyOf(const PopupWindow& window)
{
    return u"window %1"_s.arg(reinterpret_cast<quintptr>(&window));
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

QList<WebView*> HubApp::everyPage() const
{
    QList<WebView*> pages;
    for (const Service& one : m_config->config().services) { pages.append(pagesOf(one.id)); }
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
    return guest.captures > 0 ? Protection::Capture : guest.draft ? Protection::Draft
        : guest.vetoesUnload  ? Protection::UnloadVeto : Protection::None;
}

Protection HubApp::atStake(const Asked& one) const
{
    const Protection said = heldBy(one.guest);
    if (said != Protection::None || one.guest.answered || !one.page || one.page != m_manager->view(one.serviceId)) { return said; }
    // On a busy computer a page can be too slow for the time it gets here. What it said last still holds, and the list of apps shows it.
    const Protection known = m_manager->state(one.serviceId).protection;
    return known == Protection::Capture || known == Protection::Draft || known == Protection::UnloadVeto ? known : Protection::None;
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
    QTimer::singleShot(std::max(answerMs, WebView::MaxAnswerMs) + AnswerBackstopMs, this, finish);
}

// ---------------------------------------------------------------------------------------------------------- the question

void HubApp::askIfBusy(const Leaving& leaving)
{
    if (const auto known = m_leaving.find(leaving.key); known != m_leaving.end())
    {
        const Leaving& old = known->second.about;
        const QPointer<Box> box = known->second.box;
        if (old.question == leaving.question && old.details == leaving.details && old.downloads == leaving.downloads)
        {
            // Asked for a second time: the question that is open comes forward.
            known->second.about.then = leaving.then;
            if (!box) { return; }
            if (!leaving.window && (leaving.fromAnywhere || !hostWindow())) { reveal(); }
            if (box) { box->raise(); box->activateWindow(); }
            return;
        }
        // "Change the address" after "Hide", say. An answer to the first would be none to this.
        m_leaving.erase(known);
        if (box) { box->close(); }
    }
    const quint64 turn = ++m_leavingTurn;
    m_leaving.insert_or_assign(leaving.key, Asking { leaving, turn });
    /** Ends the asking. Empty when another question has taken its place. */
    const auto take = [this, key = leaving.key, turn]() -> std::function<void()>
    {
        const auto mine = m_leaving.find(key);
        if (mine == m_leaving.end() || mine->second.turn != turn) { return {}; }
        std::function<void()> then = std::move(mine->second.about.then);
        m_leaving.erase(mine);
        return then;
    };
    askPages(leaving.pages, LeaveAnswerMs, [this, leaving, turn, take, inWindow = !leaving.window.isNull()](const QList<Asked>& pages)
    {
        if (const auto mine = m_leaving.find(leaving.key); mine == m_leaving.end() || mine->second.turn != turn) { return; }
        QStringList reasons;
        for (const Protection why : { Protection::Capture, Protection::Draft, Protection::UnloadVeto })
        {
            for (const Asked& one : pages)
            {
                const Service* owner = service(one.serviceId);
                if (one.page && owner && atStake(one) == why) { reasons.append(words::holds(owner->name, why)); }
            }
        }
        for (const Asked& one : pages)
        {
            const Service* owner = service(one.serviceId);
            const bool isWaiting = one.guest.heldByBox && !one.guest.answered && atStake(one) == Protection::None;
            if (one.page && owner && isWaiting) { reasons.append(words::waits(owner->name)); }
        }
        reasons.removeDuplicates(); // An app and its window may say the same.
        if (reasons.size() > MaxReasons) { reasons = reasons.first(MaxReasons - 1) << u"More apps hold something."_s; }
        if (leaving.downloads > 0) { reasons.append(words::downloading(leaving.downloads)); }
        reasons = leaving.details + reasons;
        qCDebug(lcLeaving) << leaving.question << "after the answers of" << pages.size() << "pages. Reasons to ask:" << reasons;

        if (reasons.isEmpty() || (inWindow && !leaving.window))
        {
            if (const auto then = take()) { then(); }
            return;
        }
        // The question needs a window that can be seen. There may be none: folded dock, hidden in the tray, minimised. Or it
        // is there, below another program or below a film.
        if (leaving.window) { showPopup(*leaving.window); }
        else if (leaving.fromAnywhere || !hostWindow()) { reveal(); }
        QWidget* const parent = leaving.window ? leaving.window.get() : hostWindow();
        Question question;
        question.title = u"Comms Hub"_s;
        question.text = leaving.question;
        question.detail = reasons.join(u'\n');
        question.buttons = { u"Cancel"_s, leaving.button };
        question.byUser = true;
        const QPointer<Box> box = m_prompts->ask(parent, question, this, [take](const Answer& answer)
        {
            const auto then = take();
            qCDebug(lcLeaving) << "The answer is button" << answer.button << (then ? "" : "to a question that is over");
            if (then && answer.button == 1) { then(); }
        });
        if (const auto mine = m_leaving.find(leaving.key); mine != m_leaving.end() && mine->second.turn == turn) { mine->second.box = box; }
    });
}

// ------------------------------------------------------------------------------------------------------------- leaving

void HubApp::quit()
{
    qCDebug(lcLeaving) << "Quit was asked for" << (m_closing ? "again" : "");
    if (m_closing) { return; }
    askIfBusy({ .question = u"Quit Comms Hub?"_s, .button = u"Quit"_s, .pages = everyPage(), .downloads = m_running.size(), .fromAnywhere = true,
                .then = [this]() { quitNow(); } });
}

void HubApp::quitNow()
{
    leaveNow([this]() { emit quitRequested(); });
}

void HubApp::leaveNow(std::function<void()> then)
{
    if (m_closing) { return; }
    m_isLeaving = true;
    // First of all, so that nothing that hangs from here on can cost it.
    m_config->flush();
    // Windows' own Save As box runs a loop that does not end with Qt's.
    m_downloads->cancelDialog();
    m_engine->writeSignIns([self = QPointer<HubApp>(this), then = std::move(then)]()
    {
        qCDebug(lcLeaving) << "Everything is saved.";
        if (self && !self->m_closing) { then(); }
    });
}

void HubApp::askToClose(PopupWindow& window)
{
    const QPointer<PopupWindow> wanted(&window);
    WebView* page = window.view();
    const auto fromHere = [page](const Download& one) { return one.source == page; };
    const bool lost = !m_engine->reportsOrphanedDownloads();
    askIfBusy({ .key = keyOf(window), .question = u"Close this window?"_s, .button = u"Close"_s, .pages = { page },
                .downloads = lost ? std::count_if(m_running.cbegin(), m_running.cend(), fromHere) : 0, .window = wanted,
                // Queued: the answers may come at once, inside the event that Qt lets nobody close the window in.
                .then = [wanted]() { if (wanted) { QMetaObject::invokeMethod(wanted, &PopupWindow::closeNow, Qt::QueuedConnection); } } });
}

void HubApp::askToSendAgain(WebView& view, bool bypassCache)
{
    view.leaveFullScreen();                                 // The question comes up in the window behind it.
    const QString id = serviceIdFor(view);
    const Service* owner = service(id);
    if (m_closing || !owner) { return; }
    const Popup* popup = popupFor(view);
    const QPointer<PopupWindow> window = popup ? popup->window : nullptr;
    const QString key = window ? keyOf(*window) : id;
    askIfBusy({ .key = key, .question = window ? u"Reload this window?"_s : u"Reload %1?"_s.arg(shown(owner->name)), .button = u"Reload"_s,
                .details = { u"This page came from a form, and reloading sends that again. An order or a payment could then be made twice."_s },
                .window = window, .then = [page = QPointer<WebView>(&view), bypassCache]() { if (page) { page->reloadWithForm(bypassCache); } } });
    // A yes is meant for this page. The one that may take its place could have come from another form.
    const auto asked = m_leaving.find(key);
    if (asked == m_leaving.end() || !asked->second.box) { return; }
    connect(&view, &WebView::navigationCommitted, asked->second.box, &QWidget::close);
    connect(&view, &WebView::rendererGone, asked->second.box, &QWidget::close);
    connect(&view, &QObject::destroyed, asked->second.box, &QWidget::close);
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
        forgetAlerts(one);
        m_permissions->forget(one);
        m_sleepAsked.remove(one);
        m_silence[one].told = true; // Signed out, as the user wanted.
    }
    m_config->update([&](HubConfig& config) { for (const QString& one : ids) { config.permissions.remove(one); } });
    // None of them may open again before the old sign-in is gone, or it would live on in the new page.
    m_manager->lock(ids);
    for (const QString& one : ids)
    {
        setUnread(one, 0);
        m_looks.forget(one);
    }

    eraseProfile(id, [self = QPointer<HubApp>(this), profile, ids, name](bool ok)
    {
        if (!self || self->m_closing) { return; }
        self->m_clearing.remove(profile);
        self->m_manager->unlock(ids);
        if (ok) { self->showStatus(u"Signed out of %1 and cleared its data."_s.arg(shown(name))); }
        else { self->showStatus(words::notCleared(name), Tone::Error); }
    });
}

} // namespace hub
