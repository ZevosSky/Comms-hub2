/**
 * @file WebView2ProfileEraser.cpp
 * @brief Profile deletion, with clearing the contents as the fallback on older runtimes.
 */
#include "engine/webview2/WebView2ProfileEraser.h"

#include <utility>

namespace hub::webview2
{

namespace
{

/** Includes the time to start the browser process, for an app that is removed while everything sleeps. */
constexpr int EraseTimeoutMs = 45000;

} // namespace

ProfileEraser::ProfileEraser(std::shared_ptr<Runtime> runtime, QString profile, Way way, std::function<void(bool)> done)
    : m_runtime(std::move(runtime)), m_profile(std::move(profile)), m_way(way), m_done(std::move(done))
{
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(EraseTimeoutMs);
    connect(&m_timeout, &QTimer::timeout, this, [this]
    {
        if (m_runtime->profiles().isWithStore(m_profile)) { m_timeout.start(); } // It is not Edge that takes so long.
        else { finish(false); }
    });
    connect(m_runtime.get(), &Runtime::environmentReady, this, &ProfileEraser::start);
    connect(m_runtime.get(), &Runtime::environmentFailed, this, [this] { if (!m_started) { finish(false); } });
    m_timeout.start();
    // Later: closing the app's last page is itself put off to the next turn, and must come first.
    QMetaObject::invokeMethod(this, &ProfileEraser::begin, Qt::QueuedConnection);
}

ProfileEraser::~ProfileEraser()
{
    release();
}

void ProfileEraser::begin()
{
    if (!m_done) { return; }
    if (m_runtime->hasEnvironment()) { start(); }
    else { m_runtime->requestEnvironment(); }
}

void ProfileEraser::start()
{
    if (m_started || !m_done) { return; }
    m_started = true;
    m_browser = m_runtime->browser();
    m_opened = m_runtime->open(m_browser, m_profile, ProfileKeeper::Purpose::Erasing,
                               [this](HRESULT result, ICoreWebView2Controller* controller) { onController(result, controller); });
}

void ProfileEraser::onController(HRESULT result, ICoreWebView2Controller* controller)
{
    if (isFolderTaken(result))
    {
        // As a page does it, for as long as this may take at all.
        m_started = false;
        m_browser.reset();
        m_runtime->discardUnusedEnvironment();
        QTimer::singleShot(FolderAgainMs, this, &ProfileEraser::begin);
        return;
    }
    if (FAILED(result) || !controller)
    {
        // Already on its way out, from an earlier removal: Edge deletes the files when its last process ends.
        finish(result == HRESULT_FROM_WIN32(ERROR_DELETE_PENDING));
        return;
    }
    m_controller = ComPtr<ICoreWebView2Controller>(controller);
    m_controller->put_IsVisible(FALSE);

    ComPtr<ICoreWebView2> page;
    ComPtr<ICoreWebView2Profile> profile;
    m_controller->get_CoreWebView2(page.put());
    const auto details = page.as<ICoreWebView2_13>();
    // The name is checked because deleting the wrong app's sign-in would be worse than deleting nothing.
    if (!details || FAILED(details->get_Profile(profile.put())) ||
        readText(profile.get(), &ICoreWebView2Profile::get_ProfileName).compare(m_profile, Qt::CaseInsensitive) != 0)
    {
        finish(false);
        return;
    }

    if (m_way == Way::Empty)
    {
        clearContents(profile.get());
        return;
    }
    const auto deletable = profile.as<ICoreWebView2Profile8>();
    const bool reported = m_events.add(deletable, &ICoreWebView2Profile8::add_Deleted,
        [this](ICoreWebView2Profile*, IUnknown*) { finish(true); });
    if (!reported || FAILED(deletable->Delete())) { clearContents(profile.get()); }
}

void ProfileEraser::clearContents(ICoreWebView2Profile* profile)
{
    const auto clearable = queryAs<ICoreWebView2Profile2>(profile);
    const auto cleared = makeCallback<ICoreWebView2ClearBrowsingDataCompletedHandler>(
        m_scope, [this](HRESULT result) { finish(SUCCEEDED(result)); });
    if (!clearable || FAILED(clearable->ClearBrowsingDataAll(cleared.get()))) { finish(false); }
}

void ProfileEraser::finish(bool ok)
{
    const auto done = std::exchange(m_done, nullptr);
    if (!done) { return; }
    if (ok) { m_runtime->profiles().emptied(m_profile); }
    release();
    // Later, and last: `done` belongs to the app and may destroy the engine, and this object with it. The profile as well may
    // go only now, because it is often the one that is calling, to tell of its own end.
    QMetaObject::invokeMethod(this, [this, done, ok]
    {
        m_events.clear();
        m_isFinished = true;
        done(ok);
    }, Qt::QueuedConnection);
}

void ProfileEraser::release()
{
    m_scope.cancel();
    m_timeout.stop();
    m_controller.reset();
    m_runtime->closeSoon(std::exchange(m_opened, 0));
    m_browser.reset();
}

} // namespace hub::webview2
