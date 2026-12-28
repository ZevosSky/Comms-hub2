/**
 * @file ComSupport.h
 * @brief The small amount of COM this backend needs: a smart pointer, callbacks that die with their owner, and event
 *        registrations that remove themselves. Written by hand because MinGW ships neither WRL nor WIL.
 *
 * REFERENCE RULES
 *  - ComPtr owns exactly one reference. A raw interface pointer in a signature is always borrowed.
 *  - Edge owns the callbacks we hand it. A callback never owns a view: it holds only the owner's CallbackScope token,
 *    and once that is cancelled the body can no longer run. So there is no cycle, and nothing to run after death.
 *  - Subscriptions owns (source, token) pairs and removes each one before it lets go of the source.
 *  - No controller is closed while Edge is calling us (InsideEdge): it goes on with that page when we return, and that has
 *    ended the whole program. Closing in WebView2Store.h takes care of it.
 *
 * Everything runs on the GUI thread, which is the single-threaded apartment WebView2 calls back into. Only reference
 * counts are atomic, because a COM proxy may release from another thread.
 */
#pragma once

#include <QString>

#include <windows.h>
#include <objbase.h> // Before WebView2.h, which needs its "interface": a lean windows.h leaves that out.
#include <WebView2.h>

#include <atomic>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace hub::webview2
{

/** The interface's id. Specialised below from the SDK's IID_ constants: MinGW ignores __declspec(uuid). */
template <class Interface>
const IID& iidOf();

#define HUB_WEBVIEW2_IID(Interface) \
    template <> \
    inline const IID& iidOf<Interface>() \
    { \
        return IID_##Interface; \
    }

HUB_WEBVIEW2_IID(ICoreWebView2EnvironmentOptions)
HUB_WEBVIEW2_IID(ICoreWebView2Environment8)
HUB_WEBVIEW2_IID(ICoreWebView2Environment10)
HUB_WEBVIEW2_IID(ICoreWebView2Environment13)
HUB_WEBVIEW2_IID(ICoreWebView2Environment15)
HUB_WEBVIEW2_IID(ICoreWebView2ControllerOptions2)
HUB_WEBVIEW2_IID(ICoreWebView2Controller3)
HUB_WEBVIEW2_IID(ICoreWebView2_4)
HUB_WEBVIEW2_IID(ICoreWebView2_8)
HUB_WEBVIEW2_IID(ICoreWebView2_10)
HUB_WEBVIEW2_IID(ICoreWebView2_13)
HUB_WEBVIEW2_IID(ICoreWebView2_14)
HUB_WEBVIEW2_IID(ICoreWebView2_18)
HUB_WEBVIEW2_IID(ICoreWebView2_19)
HUB_WEBVIEW2_IID(ICoreWebView2_20)
HUB_WEBVIEW2_IID(ICoreWebView2_24)
HUB_WEBVIEW2_IID(ICoreWebView2_27)
HUB_WEBVIEW2_IID(ICoreWebView2_28)
HUB_WEBVIEW2_IID(ICoreWebView2Settings2)
HUB_WEBVIEW2_IID(ICoreWebView2Settings3)
HUB_WEBVIEW2_IID(ICoreWebView2Settings4)
HUB_WEBVIEW2_IID(ICoreWebView2Profile2)
HUB_WEBVIEW2_IID(ICoreWebView2Profile4)
HUB_WEBVIEW2_IID(ICoreWebView2Profile8)
HUB_WEBVIEW2_IID(ICoreWebView2Frame2)
HUB_WEBVIEW2_IID(ICoreWebView2Frame7)
HUB_WEBVIEW2_IID(ICoreWebView2FrameInfo2)
HUB_WEBVIEW2_IID(ICoreWebView2NavigationStartingEventArgs3)
HUB_WEBVIEW2_IID(ICoreWebView2NavigationCompletedEventArgs2)
HUB_WEBVIEW2_IID(ICoreWebView2ProcessFailedEventArgs2)
HUB_WEBVIEW2_IID(ICoreWebView2PermissionRequestedEventArgs2)
HUB_WEBVIEW2_IID(ICoreWebView2PermissionRequestedEventArgs3)

HUB_WEBVIEW2_IID(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler)
HUB_WEBVIEW2_IID(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler)
HUB_WEBVIEW2_IID(ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler)
HUB_WEBVIEW2_IID(ICoreWebView2ExecuteScriptCompletedHandler)
HUB_WEBVIEW2_IID(ICoreWebView2CallDevToolsProtocolMethodCompletedHandler)
HUB_WEBVIEW2_IID(ICoreWebView2ClearBrowsingDataCompletedHandler)
HUB_WEBVIEW2_IID(ICoreWebView2SetPermissionStateCompletedHandler)
HUB_WEBVIEW2_IID(ICoreWebView2GetProcessExtendedInfosCompletedHandler)
HUB_WEBVIEW2_IID(ICoreWebView2FindStartCompletedHandler)

HUB_WEBVIEW2_IID(ICoreWebView2NewBrowserVersionAvailableEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2BrowserProcessExitedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2NavigationStartingEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2NavigationCompletedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2ContentLoadingEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2SourceChangedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2HistoryChangedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2DocumentTitleChangedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2NewWindowRequestedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2PermissionRequestedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2ScriptDialogOpeningEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2ProcessFailedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2WindowCloseRequestedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2ContainsFullScreenElementChangedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2FrameCreatedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2FrameChildFrameCreatedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2FrameDestroyedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2DevToolsProtocolEventReceivedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2DownloadStartingEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2StateChangedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2IsDocumentPlayingAudioChangedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2BasicAuthenticationRequestedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2ClientCertificateRequestedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2ServerCertificateErrorDetectedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2LaunchingExternalUriSchemeEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2NotificationReceivedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2NotificationCloseRequestedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2ScreenCaptureStartingEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2FindMatchCountChangedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2FindActiveMatchIndexChangedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2ProfileDeletedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2ZoomFactorChangedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2AcceleratorKeyPressedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2MoveFocusRequestedEventHandler)
HUB_WEBVIEW2_IID(ICoreWebView2FocusChangedEventHandler)

#undef HUB_WEBVIEW2_IID

/** Owns one reference to a COM object. */
template <class Interface>
class ComPtr
{
public:
    ComPtr() noexcept = default;

    /** Shares a borrowed pointer: takes a reference of its own. */
    explicit ComPtr(Interface* borrowed) noexcept : m_object(borrowed)
    {
        if (m_object) { m_object->AddRef(); }
    }

    ComPtr(const ComPtr& other) noexcept : ComPtr(other.m_object) {}
    ComPtr(ComPtr&& other) noexcept : m_object(std::exchange(other.m_object, nullptr)) {}
    ~ComPtr() { reset(); }

    ComPtr& operator=(ComPtr other) noexcept
    {
        std::swap(m_object, other.m_object);
        return *this;
    }

    /** Takes over a reference the caller already owns. */
    static ComPtr adopt(Interface* owned) noexcept
    {
        ComPtr result;
        result.m_object = owned;
        return result;
    }

    void reset() noexcept
    {
        if (Interface* const object = std::exchange(m_object, nullptr)) { object->Release(); }
    }

    /** For out parameters: drops what is held, then receives the callee's reference. */
    Interface** put() noexcept
    {
        reset();
        return &m_object;
    }

    /** Another interface of the same object. Empty when this runtime does not have it. */
    template <class Other>
    ComPtr<Other> as() const noexcept
    {
        void* other = nullptr;
        if (!m_object || FAILED(m_object->QueryInterface(iidOf<Other>(), &other))) { return {}; }
        return ComPtr<Other>::adopt(static_cast<Other*>(other));
    }

    Interface* get() const noexcept { return m_object; }
    Interface* operator->() const noexcept { return m_object; }
    explicit operator bool() const noexcept { return m_object != nullptr; }

private:
    Interface* m_object = nullptr;
};

/** The same, starting from a borrowed pointer (event arguments). */
template <class Other, class Interface>
ComPtr<Other> queryAs(Interface* borrowed) noexcept
{
    return ComPtr<Interface>(borrowed).template as<Other>();
}

/** Valid only while `text` lives and is unchanged; a temporary is fine inside one call. */
inline LPCWSTR wide(const QString& text) noexcept
{
    return reinterpret_cast<LPCWSTR>(text.utf16());
}

/** Reads a string property and frees the callee's buffer. Empty on failure. `limit` bounds what a page can make us keep. */
template <class Object, class Interface>
QString readText(Object* object, HRESULT (STDMETHODCALLTYPE Interface::*getter)(LPWSTR*), qsizetype limit = -1)
{
    LPWSTR raw = nullptr;
    if (!object || FAILED((object->*getter)(&raw)) || !raw) { return {}; }
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owner(raw, &CoTaskMemFree);
    const QStringView text(raw);
    return (limit >= 0 ? text.first(qMin(limit, text.size())) : text).toString();
}

/** Reads a property of any plain type. `fallback` on failure. */
template <class Object, class Interface, class Value>
Value readValue(Object* object, HRESULT (STDMETHODCALLTYPE Interface::*getter)(Value*), Value fallback)
{
    Value value {};
    return object && SUCCEEDED((object->*getter)(&value)) ? value : fallback;
}

template <class Object, class Interface>
bool readFlag(Object* object, HRESULT (STDMETHODCALLTYPE Interface::*getter)(BOOL*), bool fallback = false)
{
    return readValue<Object, Interface, BOOL>(object, getter, fallback ? TRUE : FALSE) != FALSE;
}

/** Callbacks made with this scope run only until it is cancelled or destroyed. A member of the object they touch. */
class CallbackScope
{
public:
    CallbackScope() : m_alive(std::make_shared<bool>(true)) {}
    ~CallbackScope() { cancel(); }
    CallbackScope(const CallbackScope&) = delete;
    CallbackScope& operator=(const CallbackScope&) = delete;

    void cancel() noexcept { *m_alive = false; }
    std::shared_ptr<const bool> token() const noexcept { return m_alive; }

private:
    std::shared_ptr<bool> m_alive;
};

/** Counts our callbacks that are running, on the GUI thread as everything here. */
class InsideEdge
{
public:
    InsideEdge() noexcept { ++s_depth; }
    ~InsideEdge() { --s_depth; }
    InsideEdge(const InsideEdge&) = delete;
    InsideEdge& operator=(const InsideEdge&) = delete;

    static bool isTrue() noexcept { return s_depth > 0; }

private:
    static inline int s_depth = 0;
};

// COM interfaces have no virtual destructor by design: the last Release() deletes, and only from the final class.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif

/** Reference counting and QueryInterface for one interface. New objects start with the one reference of their maker. */
template <class Interface>
class ComObject : public Interface
{
public:
    ComObject(const ComObject&) = delete;
    ComObject& operator=(const ComObject&) = delete;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object) { return E_POINTER; }
        if (!IsEqualIID(iid, IID_IUnknown) && !IsEqualIID(iid, iidOf<Interface>()))
        {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        *object = static_cast<Interface*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return m_references.fetch_add(1, std::memory_order_relaxed) + 1; }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG left = m_references.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (left == 0) { delete this; }
        return left;
    }

protected:
    ComObject() = default;
    virtual ~ComObject() = default;

private:
    std::atomic<ULONG> m_references { 1 };
};

/** A COM handler object around a function. Edge holds the references; the last Release deletes it. */
template <class Handler, class Invoke = decltype(&Handler::Invoke)>
class Callback;

template <class Handler, class... Args>
class Callback<Handler, HRESULT (STDMETHODCALLTYPE Handler::*)(Args...)> final : public ComObject<Handler>
{
public:
    using Body = std::function<void(Args...)>;
    using Late = void (*)(Args...); ///< No captures by construction, so it cannot reach the owner that is gone.

    Callback(std::shared_ptr<const bool> alive, Body body, Late late)
        : m_alive(std::move(alive)), m_body(std::move(body)), m_late(late)
    {
    }

    HRESULT STDMETHODCALLTYPE Invoke(Args... args) override
    {
        // The body may remove this very registration, and with it Edge's reference to us.
        const ComPtr<Handler> self(this);
        const InsideEdge inside;
        try
        {
            if (*m_alive) { m_body(args...); }
            else if (m_late) { m_late(args...); }
        }
        catch (...)
        {
            // An exception must not unwind through Edge's frames.
            return E_FAIL;
        }
        return S_OK;
    }

private:
    ~Callback() override = default;

    const std::shared_ptr<const bool> m_alive;
    const Body m_body;
    const Late m_late;
};

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

/** `late` runs instead of `body` when the owner is already gone; use it only to give back what the result carries. */
template <class Handler, class Body>
ComPtr<Handler> makeCallback(const CallbackScope& scope, Body body, typename Callback<Handler>::Late late = nullptr)
{
    return ComPtr<Handler>::adopt(new Callback<Handler>(scope.token(), std::move(body), late));
}

/** Event registrations. Destroying or clearing it removes every one from its source, newest first. */
class Subscriptions
{
public:
    Subscriptions() = default;
    ~Subscriptions() { clear(); }
    Subscriptions(const Subscriptions&) = delete;
    Subscriptions& operator=(const Subscriptions&) = delete;

    /** Usage: add<&ICoreWebView2::add_SourceChanged, &ICoreWebView2::remove_SourceChanged>(core, scope, body). */
    template <auto Add, auto Remove, class Source, class Body>
    bool add(const ComPtr<Source>& source, const CallbackScope& scope, Body body)
    {
        return addTo<Remove>(source, scope, Add, std::move(body));
    }

    void clear()
    {
        // Moved out first: removing can release a callback whose captures end up back here.
        const std::vector<std::function<void()>> removals = std::exchange(m_removals, {});
        for (auto removal = removals.rbegin(); removal != removals.rend(); ++removal) { (*removal)(); }
    }

    /**
     * Forgets them without a word to Edge, for an object that comes to an end by itself. To take a handler off a frame while it
     * reports that end can stop the whole program inside Edge's library. The handlers go with the object; until then only
     * their scope keeps them quiet, so cancel that first.
     */
    void abandon() noexcept { m_removals.clear(); }

private:
    template <auto Remove, class Source, class Interface, class Handler, class Body>
    bool addTo(const ComPtr<Source>& source, const CallbackScope& scope,
               HRESULT (STDMETHODCALLTYPE Interface::*subscribe)(Handler*, EventRegistrationToken*), Body body)
    {
        if (!source) { return false; }
        EventRegistrationToken token {};
        const ComPtr<Handler> handler = makeCallback<Handler>(scope, std::move(body));
        if (FAILED((source.get()->*subscribe)(handler.get(), &token))) { return false; }
        m_removals.push_back([source, token] { (source.get()->*Remove)(token); });
        return true;
    }

    std::vector<std::function<void()>> m_removals;
};

/**
 * A decision Edge is waiting for behind a deferral. It is settled exactly once: by an answer, by the last reference
 * going away, or by the view closing, and the last two refuse. So no path leaves a deferral open.
 */
class PendingDecision
{
public:
    explicit PendingDecision(std::function<void(bool)> settle) : m_settle(std::move(settle)) {}
    ~PendingDecision() { answer(false); }
    PendingDecision(const PendingDecision&) = delete;
    PendingDecision& operator=(const PendingDecision&) = delete;

    void answer(bool allowed)
    {
        const std::function<void(bool)> settle = std::exchange(m_settle, nullptr);
        if (settle) { settle(allowed); }
    }

    bool isOpen() const noexcept { return static_cast<bool>(m_settle); }

private:
    std::function<void(bool)> m_settle;
};

/**
 * Takes the event's deferral. `apply` writes the decision into the arguments; it has no captures, so it is safe to run
 * after the view is gone. Null when Edge gave no deferral: the request has then been refused on the spot.
 */
template <class Args>
std::shared_ptr<PendingDecision> deferDecision(Args* args, void (*apply)(Args*, bool))
{
    ComPtr<ICoreWebView2Deferral> deferral;
    if (FAILED(args->GetDeferral(deferral.put())) || !deferral)
    {
        apply(args, false);
        return nullptr;
    }
    return std::make_shared<PendingDecision>([args = ComPtr<Args>(args), deferral, apply](bool allowed)
    {
        apply(args.get(), allowed);
        deferral->Complete();
    });
}

} // namespace hub::webview2
