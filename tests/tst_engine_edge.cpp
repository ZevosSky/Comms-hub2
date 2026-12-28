/**
 * @file tst_engine_edge.cpp
 * @brief An object of Edge's that reports its end is let go of after that event and with no further call. Edge's part is played
 *        here, so it needs no engine and no page. A real Edge has stopped the whole program over a frame that was treated otherwise.
 */
#ifdef _WIN32
#include "engine/webview2/WebView2GuestFrames.h"
#include "engine/webview2/WebView2Notifications.h"
#endif

#include <QTest>

#ifdef Q_OS_WIN

namespace hub::webview2
{

template <>
inline const IID& iidOf<ICoreWebView2Frame>()
{
    return IID_ICoreWebView2Frame;
}

template <>
inline const IID& iidOf<ICoreWebView2Notification>()
{
    return IID_ICoreWebView2Notification;
}

} // namespace hub::webview2

namespace
{

using namespace hub::webview2;

/** What the app did to an object. Outlives it. */
struct Fate
{
    int removed = 0; ///< Handlers taken off.
    int clicked = 0;
    int closed = 0;
    bool isInEvent = false;
    bool isGone = false;
    bool wentInEvent = false;
};

/** One event, and the counting of what goes on around it. */
template <class Interface, class Handler>
class Ending : public ComObject<Interface>
{
public:
    /** This may delete the object, as with Edge. */
    void end()
    {
        Fate& fate = m_fate;
        const std::vector<ComPtr<Handler>> handlers = m_handlers;
        fate.isInEvent = true;
        for (const auto& handler : handlers) { handler->Invoke(this, nullptr); }
        fate.isInEvent = false;
    }

protected:
    explicit Ending(Fate& fate) : m_fate(fate) {}
    ~Ending() override
    {
        m_fate.isGone = true;
        m_fate.wentInEvent = m_fate.isInEvent;
    }

    HRESULT add(Handler* handler, EventRegistrationToken* token)
    {
        m_handlers.emplace_back(handler);
        token->value = static_cast<__int64>(m_handlers.size());
        return S_OK;
    }
    HRESULT remove()
    {
        ++m_fate.removed;
        return S_OK;
    }

    Fate& m_fate;

private:
    std::vector<ComPtr<Handler>> m_handlers;
};

class Frame final : public Ending<ICoreWebView2Frame, ICoreWebView2FrameDestroyedEventHandler>
{
public:
    explicit Frame(Fate& fate) : Ending(fate) {}

    HRESULT STDMETHODCALLTYPE add_Destroyed(ICoreWebView2FrameDestroyedEventHandler* handler, EventRegistrationToken* token) override
    {
        return add(handler, token);
    }
    HRESULT STDMETHODCALLTYPE remove_Destroyed(EventRegistrationToken) override { return remove(); }
    HRESULT STDMETHODCALLTYPE get_Name(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE add_NameChanged(ICoreWebView2FrameNameChangedEventHandler*, EventRegistrationToken*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE remove_NameChanged(EventRegistrationToken) override { return remove(); }
    HRESULT STDMETHODCALLTYPE AddHostObjectToScriptWithOrigins(LPCWSTR, VARIANT*, UINT32, LPCWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE RemoveHostObjectFromScript(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE IsDestroyed(BOOL*) override { return E_NOTIMPL; }
};

class Notification final : public Ending<ICoreWebView2Notification, ICoreWebView2NotificationCloseRequestedEventHandler>
{
public:
    explicit Notification(Fate& fate) : Ending(fate) {}

    HRESULT STDMETHODCALLTYPE add_CloseRequested(ICoreWebView2NotificationCloseRequestedEventHandler* handler,
                                                 EventRegistrationToken* token) override
    {
        return add(handler, token);
    }
    HRESULT STDMETHODCALLTYPE remove_CloseRequested(EventRegistrationToken) override { return remove(); }
    HRESULT STDMETHODCALLTYPE ReportShown() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ReportClicked() override
    {
        ++m_fate.clicked;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ReportClosed() override
    {
        ++m_fate.closed;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_Body(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_Direction(COREWEBVIEW2_TEXT_DIRECTION_KIND*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_Language(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_Tag(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_IconUri(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_Title(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_BadgeUri(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_BodyImageUri(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_ShouldRenotify(BOOL*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_RequiresInteraction(BOOL*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_IsSilent(BOOL*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_Timestamp(double*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetVibrationPattern(UINT32*, UINT64**) override { return E_NOTIMPL; }
};

} // namespace

#endif

class TestEdge : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void frameEnds();
    void pageClosesItsNotification();
    void notificationIsReportedOnce();
};

void TestEdge::initTestCase()
{
#ifndef Q_OS_WIN
    QSKIP("Only WebView2 has these objects.");
#endif
}

void TestEdge::frameEnds()
{
#ifdef Q_OS_WIN
    Fate ended;
    Fate left;
    auto frame = ComPtr<Frame>::adopt(new Frame(ended));
    Frame* const borrowed = frame.get();
    GuestFrames frames;
    frames.add(borrowed);
    frames.add(ComPtr<Frame>::adopt(new Frame(left)).get());
    frame.reset(); // From here on only the app holds it.
    QVERIFY(!ended.isGone);

    borrowed->end();
    QVERIFY(!ended.wentInEvent);
    QTRY_VERIFY(ended.isGone);
    QVERIFY(!left.isGone);
    frames.clear();
    QVERIFY(left.isGone);
    QCOMPARE(ended.removed + left.removed, 0);
#endif
}

void TestEdge::pageClosesItsNotification()
{
#ifdef Q_OS_WIN
    Fate first;
    Fate second;
    NotificationList shown;
    auto notification = ComPtr<Notification>::adopt(new Notification(first));
    Notification* const borrowed = notification.get();
    const hub::WebNotification known = shown.take(borrowed, {});
    notification.reset();
    QVERIFY(!first.isGone);

    borrowed->end();
    QVERIFY(!first.wentInEvent);
    known.click(); // The toast may still be on the screen.
    known.close();
    shown.take(ComPtr<Notification>::adopt(new Notification(second)).get(), {});
    QVERIFY(first.isGone);
    QCOMPARE(first.clicked + first.closed + first.removed, 0); // Edge knows.

    shown.forget(); // The browser has gone.
    QVERIFY(second.isGone);
    QCOMPARE(second.closed + second.removed, 0);
#endif
}

void TestEdge::notificationIsReportedOnce()
{
#ifdef Q_OS_WIN
    Fate clicked;
    Fate open;
    {
        NotificationList shown;
        const hub::WebNotification known = shown.take(ComPtr<Notification>::adopt(new Notification(clicked)).get(), {});
        known.click();
        known.click();
        known.close();
        shown.take(ComPtr<Notification>::adopt(new Notification(open)).get(), {});
    }
    QCOMPARE(clicked.clicked, 1);
    QCOMPARE(clicked.closed, 1);
    QCOMPARE(open.closed, 1); // With its page.
    QVERIFY(clicked.isGone && open.isGone);
#endif
}

QTEST_MAIN(TestEdge)
#include "tst_engine_edge.moc"
