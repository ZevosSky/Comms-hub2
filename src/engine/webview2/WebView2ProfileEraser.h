/**
 * @file WebView2ProfileEraser.h
 * @brief Deletes one app's browser profile, or empties it. Edge offers that only on a profile that is open, so this opens
 *        a hidden page in it, deletes, and closes the page again.
 */
#pragma once

#include "engine/webview2/WebView2Runtime.h"

#include <QObject>
#include <QTimer>

#include <functional>
#include <memory>

namespace hub::webview2
{

class ProfileEraser final : public QObject
{
    Q_OBJECT

public:
    /** Empty: for an app that stays. Edge refuses the name of a deleted profile until its last process has ended. */
    enum class Way { Delete, Empty };

    /** `done` runs once, never from inside this constructor, unless this object is destroyed first. */
    ProfileEraser(std::shared_ptr<Runtime> runtime, QString profile, Way way, std::function<void(bool)> done);
    ~ProfileEraser() override;

    /** `done` has been called, or is about to be: this object is no longer needed. */
    bool isFinished() const noexcept { return m_isFinished; }

private:
    void begin();
    void start();
    void onController(HRESULT result, ICoreWebView2Controller* controller);
    void clearContents(ICoreWebView2Profile* profile);
    void finish(bool ok);
    void release();

    const std::shared_ptr<Runtime> m_runtime;
    std::shared_ptr<Browser> m_browser; ///< Held while the hidden page is open.
    const QString m_profile;
    const Way m_way;
    std::function<void(bool)> m_done;
    QTimer m_timeout;
    bool m_started = false;
    bool m_isFinished = false;
    quint64 m_opened = 0;     ///< What the runtime calls the hidden page.
    ComPtr<ICoreWebView2Controller> m_controller;
    Subscriptions m_events;
    CallbackScope m_scope;
};

} // namespace hub::webview2
