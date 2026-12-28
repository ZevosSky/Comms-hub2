/**
 * @file WebView2Notifications.cpp
 * @brief Tells the page that its notification was shown, clicked or closed.
 */
#include "engine/webview2/WebView2Notifications.h"

namespace hub::webview2
{

namespace
{

/** A page that never closes its notifications must not keep more of them than a person could look at. */
constexpr std::size_t MaxShown = 50;
constexpr qsizetype MaxTitle = 500;
constexpr qsizetype MaxBody = 4000;
constexpr qsizetype MaxTag = 200;

} // namespace

void NotificationList::Shown::end(bool clicked, bool report)
{
    const ComPtr<ICoreWebView2Notification> notification = std::exchange(object, {});
    if (!notification) { return; }
    events.clear();
    if (clicked) { notification->ReportClicked(); }
    // A clicked toast leaves the screen as well, and the browser forgets a notification only when it is closed.
    if (report) { notification->ReportClosed(); }
}

WebNotification NotificationList::take(ICoreWebView2Notification* notification, const QUrl& origin)
{
    std::erase_if(m_shown, [](const auto& shown) { return !shown->object; });
    if (m_shown.size() >= MaxShown)
    {
        const std::shared_ptr<Shown> oldest = m_shown.front();
        m_shown.erase(m_shown.begin());
        oldest->end(false, true);
    }

    const auto shown = std::make_shared<Shown>();
    shown->object = ComPtr<ICoreWebView2Notification>(notification);
    const std::weak_ptr<Shown> known = shown;
    // The page closed it. Edge knows already, and gets no word back during its own.
    shown->events.add<&ICoreWebView2Notification::add_CloseRequested, &ICoreWebView2Notification::remove_CloseRequested>(
        shown->object, m_scope, [known](ICoreWebView2Notification*, IUnknown*)
        {
            const auto current = known.lock();
            if (!current) { return; }
            current->events.abandon();
            current->end(false, false);
        });
    m_shown.push_back(shown);
    notification->ReportShown();

    WebNotification result;
    result.title = readText(notification, &ICoreWebView2Notification::get_Title, MaxTitle);
    result.body = readText(notification, &ICoreWebView2Notification::get_Body, MaxBody);
    result.tag = readText(notification, &ICoreWebView2Notification::get_Tag, MaxTag);
    result.origin = origin;
    result.silent = readFlag(notification, &ICoreWebView2Notification::get_IsSilent);
    result.click = [known] { if (const auto current = known.lock()) { current->end(true, true); } };
    result.close = [known] { if (const auto current = known.lock()) { current->end(false, true); } };
    return result;
}

void NotificationList::closeAll()
{
    m_scope.cancel();
    const auto shown = std::exchange(m_shown, {});
    for (const auto& notification : shown) { notification->end(false, true); }
}

} // namespace hub::webview2
