/**
 * @file WebView2Store.h
 * @brief What ProfileKeeper needs of Edge and of Windows. Every decision is there, none is here.
 */
#pragma once

#include "engine/common/ProfileKeeper.h"
#include "engine/webview2/ComSupport.h"

#include <QString>

#include <memory>

namespace hub::webview2
{

struct Browser;

/** One controller. Hidden until its owner gets it. */
class ControllerPage final : public KeptPage
{
public:
    ControllerPage(std::shared_ptr<Browser> browser, ICoreWebView2Controller* controller);
    ~ControllerPage() override { ControllerPage::close(); }

    ICoreWebView2Controller* controller() const noexcept { return m_controller.get(); }
    quint32 process() const;                                ///< Of the browser. 0: unknown.

    void findMark(std::function<void(std::optional<bool> found)> answer) override;
    void setMark() override;
    void devTools(const char16_t* method, const SecretText& parameters, Answer answer) override;
    void refuseAll() override;
    void close() override;

private:
    std::shared_ptr<Browser> m_browser; ///< In use as long as this page is open.
    ComPtr<ICoreWebView2Controller> m_controller;
    ComPtr<ICoreWebView2_14> m_page;
    ComPtr<ICoreWebView2CookieManager> m_cookies;
    Subscriptions m_events;
    CallbackScope m_scope;
};

/** Whether anybody has the profile's cookies open. Edge itself lets nobody else in while it has. */
CookieFile lookAtCookies(const QString& userDataFolder, const QString& profile);

/** Windows keeps the key, and only this process can use it. */
SessionVault::Cipher memoryCipher();

} // namespace hub::webview2
