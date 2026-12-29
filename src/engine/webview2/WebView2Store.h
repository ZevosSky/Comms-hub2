/**
 * @file WebView2Store.h
 * @brief What ProfileKeeper needs of Edge and of Windows. Every decision is there, none is here.
 */
#pragma once

#include "engine/common/ProfileKeeper.h"
#include "engine/webview2/ComSupport.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include <memory>
#include <vector>

namespace hub::webview2
{

struct Browser;

/** All we hold of one controller. It is closed when this goes. */
struct OpenPage
{
    OpenPage() = default;
    ~OpenPage();
    OpenPage(const OpenPage&) = delete;
    OpenPage& operator=(const OpenPage&) = delete;

    std::shared_ptr<Browser> browser; ///< In use as long as this page is open.
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2_14> page;
    ComPtr<ICoreWebView2CookieManager> cookies;
    Subscriptions refusals;           ///< They hold until the page is closed.
};

/** What we give up while Edge is calling us: a page, or what else may be the one that calls. It stays until Edge has its answer. */
class Closing final : public QObject
{
    Q_OBJECT

public:
    explicit Closing(QObject* parent = nullptr);

    void add(std::shared_ptr<void> object);                 ///< The last reference, or it goes with that.

private:
    std::vector<std::shared_ptr<void>> m_waiting;
    QTimer m_timer;
};

/** One controller. Hidden until its owner gets it. */
class ControllerPage final : public KeptPage
{
public:
    ControllerPage(std::shared_ptr<Browser> browser, ICoreWebView2Controller* controller, Closing* closing);
    ~ControllerPage() override { ControllerPage::close(); }

    ICoreWebView2Controller* controller() const noexcept { return m_open ? m_open->controller.get() : nullptr; }
    quint32 process() const;                                ///< Of the browser. 0: unknown.
    QString folder() const;                                 ///< Of the profile. Empty: Edge does not say.

    void findMark(std::function<void(std::optional<bool> found)> answer) override;
    void setMark() override;
    void devTools(const char16_t* method, const SecretText& parameters, Answer answer) override;
    void refuseAll() override;
    void close() override;

private:
    std::unique_ptr<OpenPage> m_open;   ///< Null once it is closed.
    const QPointer<Closing> m_closing;
    CallbackScope m_scope;
};

/** Whether anybody has the profile's cookies open, or the storage of its pages, where some sites keep the sign-in. */
CookieFile lookAtSignIns(const QString& profileFolder);

/** Whether a browser runs with this data folder, ours or one that is still ending. */
bool isBrowserIn(const QString& userDataFolder);

/** Windows keeps the key, and only this process can use it. */
SessionVault::Cipher memoryCipher();

} // namespace hub::webview2
