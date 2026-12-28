/**
 * @file WebView2Notifications.h
 * @brief Notifications a page raised that the app shows itself. Keeps the page's side alive until each one ended.
 */
#pragma once

#include "engine/WebView.h"
#include "engine/webview2/ComSupport.h"

#include <memory>
#include <vector>

namespace hub::webview2
{

class NotificationList
{
public:
    NotificationList() = default;
    ~NotificationList() { closeAll(); }
    NotificationList(const NotificationList&) = delete;
    NotificationList& operator=(const NotificationList&) = delete;

    /** Copies the texts and returns closures that stay harmless when they run late or after the page is gone. */
    WebNotification take(ICoreWebView2Notification* notification, const QUrl& origin);
    void closeAll();
    void forget() { m_shown.clear(); } ///< The page has gone with its browser, and there is nobody to tell.

private:
    struct Shown
    {
        ComPtr<ICoreWebView2Notification> object;
        Subscriptions events;
        bool isOver = false;
        void end(bool clicked);
    };

    std::vector<std::shared_ptr<Shown>> m_shown;
};

} // namespace hub::webview2
