/**
 * @file tst_engine_edge.cpp
 * @brief What the app still does to an object of Edge's that has come to its end: nothing in the event that says so, and to a page
 *        that went with its browser nothing at all but to close it. Edge's part is played here, so it needs no engine and no page.
 *        A real Edge has stopped the whole program over a frame that was treated otherwise.
 */
#include "engine/common/GraphicsCard.h"
#ifdef _WIN32
#include "boxes/Box.h"
#include "core/ServiceManager.h"
#include "engine/common/SignInDialog.h"
#include "engine/webview2/WebView2ProfileEraser.h"
#include "engine/webview2/WebView2View.h"
#include "platform/UserHere.h"
#include "platform/dock/DockStage.h"
#endif

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

#ifdef Q_OS_WIN

#include <array>
#include <cstring>
#include <cwchar>
#include <list>
#include <map>
#include <set>
#include <type_traits>

namespace
{

using namespace hub;
using namespace hub::webview2;

/**
 * Plays any object of Edge's. It is every interface that it is asked for, which works because those of one object only ever add
 * to each other. A call that the test says nothing about gets `otherwise`. It counts its references, and belongs to the test.
 */
class Fake
{
public:
    explicit Fake(HRESULT otherwise = E_NOTIMPL) : m_table(s_table.data()), m_otherwise(otherwise) {}
    Fake(const Fake&) = delete;
    Fake& operator=(const Fake&) = delete;

    template <class Interface>
    Interface* as() { return reinterpret_cast<Interface*>(this); }

    /** `body` answers this call. */
    template <class Interface, class... Args>
    void on(HRESULT (STDMETHODCALLTYPE Interface::*method)(Args...), std::type_identity_t<std::function<HRESULT(Args...)>> body)
    {
        static_assert(sizeof...(Args) <= std::tuple_size_v<Given>);
        m_bodies[placeOf(method)] = [body = std::move(body)](const Given& given)
        {
            const auto call = [&]<std::size_t... At>(std::index_sequence<At...>) { return body(read<Args>(std::get<At>(given))...); };
            return call(std::index_sequence_for<Args...>());
        };
    }
    template <class Interface, class Value>
    void gives(HRESULT (STDMETHODCALLTYPE Interface::*getter)(Value*), std::type_identity_t<Value> value)
    {
        on(getter, [value](Value* out) { *out = value; return S_OK; });
    }
    template <class Interface, class Object>
    void gives(HRESULT (STDMETHODCALLTYPE Interface::*getter)(Object**), Fake& object)
    {
        on(getter, [&object](Object** out) { ++object.m_references; *out = object.as<Object>(); return S_OK; });
    }
    template <class Interface>
    void gives(HRESULT (STDMETHODCALLTYPE Interface::*getter)(LPWSTR*), const wchar_t* text)
    {
        on(getter, [text](LPWSTR* out)
        {
            const std::size_t bytes = (std::wcslen(text) + 1) * sizeof(wchar_t);
            *out = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
            std::memcpy(*out, text, bytes);
            return S_OK;
        });
    }
    /** `handler` is what the app wants to hear this event with. */
    template <class Interface, class Handler>
    void tells(HRESULT (STDMETHODCALLTYPE Interface::*add)(Handler*, EventRegistrationToken*), ComPtr<Handler>& handler)
    {
        on(add, [&handler](Handler* given, EventRegistrationToken*) { handler = ComPtr<Handler>(given); return S_OK; });
    }

    /** From here on every call is counted. */
    void watch() { m_calls.clear(); }
    int calls() const { return static_cast<int>(m_calls.size()); }
    template <class Interface, class... Args>
    int calls(HRESULT (STDMETHODCALLTYPE Interface::*method)(Args...)) const { return static_cast<int>(m_calls.count(placeOf(method))); }
    bool isHeld() const { return m_references > 0; }

private:
    using Given = std::array<void*, 3>;
    using Entry = HRESULT (STDMETHODCALLTYPE*)(Fake*, void*, void*, void*);

    /** Windows passes the first arguments in registers whatever their number, and here all are as small as a pointer. */
    template <std::size_t Place>
    static HRESULT STDMETHODCALLTYPE entry(Fake* self, void* first, void* second, void* third)
    {
        return self->called(Place, { first, second, third });
    }
    template <std::size_t... Place>
    static constexpr std::array<Entry, sizeof...(Place)> tableOf(std::index_sequence<Place...>) { return { &entry<Place>... }; }

    template <class Value>
    static Value read(void* given)
    {
        static_assert(sizeof(Value) <= sizeof(given));
        Value value {};
        std::memcpy(&value, &given, sizeof(value));
        return value;
    }

    /** Where this method is in the table. Told by the call itself, since compilers differ in what such a pointer holds. */
    template <class Interface, class... Args>
    static std::size_t placeOf(HRESULT (STDMETHODCALLTYPE Interface::*method)(Args...))
    {
        Fake probe;
        (probe.as<Interface>()->*method)(Args {}...);
        return *probe.m_calls.cbegin();
    }

    HRESULT called(std::size_t place, const Given& given)
    {
        switch (place)
        {
        case 0: // QueryInterface()
            ++m_references;
            *static_cast<void**>(given.at(1)) = this;
            return S_OK;
        case 1: return ++m_references;
        case 2: return --m_references;
        default: break;
        }
        m_calls.insert(place);
        const auto body = m_bodies.find(place);
        return body == m_bodies.end() ? m_otherwise : body->second(given);
    }

    static const std::array<Entry, 200> s_table;

    const void* const m_table; ///< First, where every COM object has it.
    const HRESULT m_otherwise;
    LONG m_references = 0;
    std::multiset<std::size_t> m_calls;
    std::map<std::size_t, std::function<HRESULT(const Given&)>> m_bodies;
};

const std::array<Fake::Entry, 200> Fake::s_table = Fake::tableOf(std::make_index_sequence<200>());

/** Keeps the page waiting for its answers. */
class Delegate final : public WebViewDelegate
{
public:
    void newWindow(WebView&, std::shared_ptr<NewWindowRequest>) override {}
    void permission(WebView&, const QUrl&, Permission, std::function<void(bool)> answer) override { answers.push_back(std::move(answer)); }
    QString screenAsker(WebView&, const QUrl&) override { return {}; }
    void screenChosen(WebView&) override {}
    void notification(WebView&, WebNotification) override {}
    void externalLink(WebView&, const QUrl&, bool) override {}
    bool allowNavigation(WebView&, const QUrl&, bool) override { return true; }
    QString downloadPath(WebView&, const QString& name, const DownloadOrigin&) override { return name; }
    void moreDownloads(WebView&, const QUrl&, std::function<void(bool)> answer) override { answer(true); }
    void downloadFinished(WebView&, const QString&, bool, DownloadProblem) override {}
    void closeRequested(WebView&) override {}
    bool keyPressed(WebView&, int, Qt::KeyboardModifiers, bool) override { return false; }

    std::vector<std::function<void(bool)>> answers;
};

constexpr auto Profile = L"app-edge";
constexpr auto Address = L"https://edge.invalid/";

/** A browser with one page. That has a frame, a notification and a download, and waits for a permission and for the answer to a box. */
struct Edge
{
    Edge()
    {
        s_edge = this;
        environment.gives(&ICoreWebView2Environment10::CreateCoreWebView2ControllerOptions, options);
        options.gives(&ICoreWebView2ControllerOptions::get_ProfileName, Profile);
        environment.on(&ICoreWebView2Environment10::CreateCoreWebView2ControllerWithOptions,
                       [this](HWND, ICoreWebView2ControllerOptions*, ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* made)
                       {
                           if (pageRefusals > 0)
                           {
                               --pageRefusals;
                               // Not from inside the question, as Edge does it. It matters here: whoever asks holds the environment.
                               QTimer::singleShot(0, qApp, [code = refusal, held = ComPtr(made)] { held->Invoke(code, nullptr); });
                               return S_OK;
                           }
                           return made->Invoke(S_OK, controller.as<ICoreWebView2Controller>());
                       });
        environment.tells(&ICoreWebView2Environment5::add_BrowserProcessExited, browserExited);
        controller.gives(&ICoreWebView2Controller::get_CoreWebView2, page);
        controller.on(&ICoreWebView2Controller::Close, [this] { wasClosedInEvent = wasClosedInEvent || isInEvent; return S_OK; });
        page.gives(&ICoreWebView2::get_Settings, settings);
        page.gives(&ICoreWebView2::get_BrowserProcessId, Process);
        page.gives(&ICoreWebView2_13::get_Profile, profile);
        profile.gives(&ICoreWebView2Profile::get_ProfileName, Profile);
        page.tells(&ICoreWebView2::add_ProcessFailed, processFailed);
        page.tells(&ICoreWebView2::add_PermissionRequested, permissionRequested);
        page.tells(&ICoreWebView2::add_ScriptDialogOpening, scriptDialogOpening);
        page.tells(&ICoreWebView2::add_ContainsFullScreenElementChanged, fullScreenChanged);
        page.tells(&ICoreWebView2_4::add_FrameCreated, frameCreated);
        page.tells(&ICoreWebView2_4::add_DownloadStarting, downloadStarting);
        page.tells(&ICoreWebView2_24::add_NotificationReceived, notificationReceived);
        page.tells(&ICoreWebView2::add_NavigationStarting, navigationStarting);
        page.tells(&ICoreWebView2::add_ContentLoading, contentLoading);
        page.tells(&ICoreWebView2::add_NavigationCompleted, navigationCompleted);
        page.tells(&ICoreWebView2_10::add_BasicAuthenticationRequested, passwordRequested);
        page.on(&ICoreWebView2::CallDevToolsProtocolMethod, [this](LPCWSTR method, LPCWSTR with, ICoreWebView2CallDevToolsProtocolMethodCompletedHandler* waits)
        {
            sent.append(QString::fromWCharArray(method) + u' ' + QString::fromWCharArray(with));
            unanswered.emplace_back(waits);
            return S_OK;
        });
        profile.tells(&ICoreWebView2Profile8::add_Deleted, profileDeleted);
        profile.on(&ICoreWebView2Profile8::Delete, [] { return S_OK; });

        newFrame.gives(&ICoreWebView2FrameCreatedEventArgs::get_Frame, frame);
        frame.tells(&ICoreWebView2Frame::add_Destroyed, frameDestroyed);
        newNotification.on(&ICoreWebView2NotificationReceivedEventArgs::put_Handled, [](BOOL) { return S_OK; });
        newNotification.gives(&ICoreWebView2NotificationReceivedEventArgs::get_Notification, notification);
        newDownload.gives(&ICoreWebView2DownloadStartingEventArgs::get_DownloadOperation, download);
        newDownload.gives(&ICoreWebView2DownloadStartingEventArgs::get_ResultFilePath, L"C:\\file.txt");
        newDownload.gives(&ICoreWebView2DownloadStartingEventArgs::GetDeferral, downloadWaits);
        newDownload.on(&ICoreWebView2DownloadStartingEventArgs::put_ResultFilePath, [](LPCWSTR) { return S_OK; });
        download.gives(&ICoreWebView2DownloadOperation::get_State, COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS);
        download.on(&ICoreWebView2DownloadOperation::add_StateChanged, [](auto*...) { return S_OK; });
        question.gives(&ICoreWebView2PermissionRequestedEventArgs::get_Uri, Address);
        question.gives(&ICoreWebView2PermissionRequestedEventArgs::get_PermissionKind, COREWEBVIEW2_PERMISSION_KIND_CLIPBOARD_READ);
        question.gives(&ICoreWebView2PermissionRequestedEventArgs::GetDeferral, questionWaits);
        box.gives(&ICoreWebView2ScriptDialogOpeningEventArgs::get_Uri, Address);
        box.gives(&ICoreWebView2ScriptDialogOpeningEventArgs::get_Kind, COREWEBVIEW2_SCRIPT_DIALOG_KIND_CONFIRM);
        box.gives(&ICoreWebView2ScriptDialogOpeningEventArgs::GetDeferral, boxWaits);
    }

    static LoaderApi loader()
    {
        LoaderApi api;
        api.createEnvironment = [](PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions* options,
                                   ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* made)
        {
            ++s_edge->environments;
            s_edge->switches = readText(options, &ICoreWebView2EnvironmentOptions::get_AdditionalBrowserArguments);
            s_edge->isForUsAlone = readFlag(queryAs<ICoreWebView2EnvironmentOptions2>(options).get(),
                                            &ICoreWebView2EnvironmentOptions2::get_ExclusiveUserDataFolderAccess);
            if (s_edge->environmentRefusals > 0) { --s_edge->environmentRefusals; return made->Invoke(s_edge->refusal, nullptr); }
            return made->Invoke(S_OK, s_edge->environment.as<ICoreWebView2Environment>());
        };
        return api;
    }

    void pageAsks()
    {
        ICoreWebView2* const sender = page.as<ICoreWebView2>();
        frameCreated->Invoke(sender, newFrame.as<ICoreWebView2FrameCreatedEventArgs>());
        notificationReceived->Invoke(sender, newNotification.as<ICoreWebView2NotificationReceivedEventArgs>());
        downloadStarting->Invoke(sender, newDownload.as<ICoreWebView2DownloadStartingEventArgs>());
        permissionRequested->Invoke(sender, question.as<ICoreWebView2PermissionRequestedEventArgs>());
        scriptDialogOpening->Invoke(sender, box.as<ICoreWebView2ScriptDialogOpeningEventArgs>());
    }

    void processEnds(COREWEBVIEW2_PROCESS_FAILED_KIND kind)
    {
        Fake args;
        args.gives(&ICoreWebView2ProcessFailedEventArgs::get_ProcessFailedKind, kind);
        event([&] { processFailed->Invoke(page.as<ICoreWebView2>(), args.as<ICoreWebView2ProcessFailedEventArgs>()); });
    }

    /** What the environment says once the browser and all of its helpers have gone. */
    void browserEnds(COREWEBVIEW2_BROWSER_PROCESS_EXIT_KIND kind, UINT32 process = Process)
    {
        Fake args;
        args.gives(&ICoreWebView2BrowserProcessExitedEventArgs::get_BrowserProcessExitKind, kind);
        args.gives(&ICoreWebView2BrowserProcessExitedEventArgs::get_BrowserProcessId, process);
        event([&] { browserExited->Invoke(environment.as<ICoreWebView2Environment>(), args.as<ICoreWebView2BrowserProcessExitedEventArgs>()); });
    }

    /** Whether the page may go there. `form`: with one that it sends. */
    bool mayGo(COREWEBVIEW2_NAVIGATION_KIND kind, bool form)
    {
        Fake args;
        Fake headers;
        args.gives(&ICoreWebView2NavigationStartingEventArgs::get_Uri, Address);
        args.gives(&ICoreWebView2NavigationStartingEventArgs3::get_NavigationKind, kind);
        args.gives(&ICoreWebView2NavigationStartingEventArgs::get_NavigationId, ++navigations);
        args.gives(&ICoreWebView2NavigationStartingEventArgs::get_RequestHeaders, headers);
        headers.on(&ICoreWebView2HttpRequestHeaders::Contains, [form](LPCWSTR name, BOOL* found)
        {
            *found = form && std::wcscmp(name, L"Content-Type") == 0;
            return S_OK;
        });
        event([&] { navigationStarting->Invoke(page.as<ICoreWebView2>(), args.as<ICoreWebView2NavigationStartingEventArgs>()); });
        return args.calls(&ICoreWebView2NavigationStartingEventArgs::put_Cancel) == 0;
    }

    /** A document has come. `own`: one of Edge's, because there is none of the server's. */
    void documentComes(bool own)
    {
        Fake args;
        args.gives(&ICoreWebView2ContentLoadingEventArgs::get_IsErrorPage, own ? TRUE : FALSE);
        event([&] { contentLoading->Invoke(page.as<ICoreWebView2>(), args.as<ICoreWebView2ContentLoadingEventArgs>()); });
    }

    /** All of it, and this is what the server said. */
    void navigationEnds(int status)
    {
        Fake args;
        args.gives(&ICoreWebView2NavigationCompletedEventArgs::get_NavigationId, navigations);
        args.gives(&ICoreWebView2NavigationCompletedEventArgs::get_IsSuccess, status < 400 ? TRUE : FALSE);
        args.gives(&ICoreWebView2NavigationCompletedEventArgs2::get_HttpStatusCode, status);
        event([&] { navigationCompleted->Invoke(page.as<ICoreWebView2>(), args.as<ICoreWebView2NavigationCompletedEventArgs>()); });
    }

    /** The page fills the screen, or has stopped doing so. */
    void filmPlays(bool on)
    {
        page.gives(&ICoreWebView2::get_ContainsFullScreenElement, on ? TRUE : FALSE);
        event([&] { fullScreenChanged->Invoke(page.as<ICoreWebView2>(), nullptr); });
    }

    /** With a box, and stands still. */
    void pageWaits() { event([&] { scriptDialogOpening->Invoke(page.as<ICoreWebView2>(), box.as<ICoreWebView2ScriptDialogOpeningEventArgs>()); }); }

    /** To what the app has asked over DevTools. */
    void answer(HRESULT result, LPCWSTR json = L"{}")
    {
        for (const auto& waits : std::exchange(unanswered, {})) { event([&] { waits->Invoke(result, json); }); }
    }

    void event(const std::function<void()>& tell)
    {
        isInEvent = true;
        tell();
        isInEvent = false;
    }

    std::vector<Fake*> ofThePage()
    {
        return { &controller, &page, &profile, &frame, &notification, &download, &downloadWaits, &question, &questionWaits, &box, &boxWaits };
    }
    int calls()
    {
        int sum = 0;
        for (const Fake* const one : ofThePage()) { sum += one->calls(); }
        return sum;
    }

    static inline Edge* s_edge = nullptr;
    static constexpr UINT32 Process = 4711;

    Fake environment;
    Fake options { S_OK };
    Fake controller;
    Fake page;
    Fake settings { S_OK };
    Fake profile;
    Fake newFrame;
    Fake frame;
    Fake newNotification;
    Fake notification;
    Fake newDownload;
    Fake download;
    Fake downloadWaits;
    Fake question;
    Fake questionWaits;
    Fake box;
    Fake boxWaits;
    ComPtr<ICoreWebView2NavigationStartingEventHandler> navigationStarting;
    ComPtr<ICoreWebView2ContentLoadingEventHandler> contentLoading;
    ComPtr<ICoreWebView2NavigationCompletedEventHandler> navigationCompleted;
    ComPtr<ICoreWebView2BasicAuthenticationRequestedEventHandler> passwordRequested;
    ComPtr<ICoreWebView2BrowserProcessExitedEventHandler> browserExited;
    ComPtr<ICoreWebView2ProcessFailedEventHandler> processFailed;
    ComPtr<ICoreWebView2PermissionRequestedEventHandler> permissionRequested;
    ComPtr<ICoreWebView2ScriptDialogOpeningEventHandler> scriptDialogOpening;
    ComPtr<ICoreWebView2ContainsFullScreenElementChangedEventHandler> fullScreenChanged;
    ComPtr<ICoreWebView2FrameCreatedEventHandler> frameCreated;
    ComPtr<ICoreWebView2FrameDestroyedEventHandler> frameDestroyed;
    ComPtr<ICoreWebView2NotificationReceivedEventHandler> notificationReceived;
    ComPtr<ICoreWebView2DownloadStartingEventHandler> downloadStarting;
    ComPtr<ICoreWebView2ProfileDeletedEventHandler> profileDeleted;
    std::vector<ComPtr<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>> unanswered;
    QStringList sent; ///< Over DevTools.
    UINT64 navigations = 0;
    int environments = 0; ///< That were asked for, and how for the last one.
    QString switches;
    bool isForUsAlone = false;
    int environmentRefusals = 0; ///< So many are still to come.
    int pageRefusals = 0;
    HRESULT refusal = E_UNEXPECTED;
    bool isInEvent = false;
    bool wasClosedInEvent = false;
};

/** A server that wants a name and a password. */
struct Asking
{
    Asking(Edge& edge, const wchar_t* address, const wchar_t* challenge)
    {
        using Args = ICoreWebView2BasicAuthenticationRequestedEventArgs;
        args.gives(&Args::get_Uri, address);
        args.gives(&Args::get_Challenge, challenge);
        args.gives(&Args::GetDeferral, waits);
        args.gives(&Args::get_Response, response);
        args.on(&Args::put_Cancel, [this](BOOL cancel) { isCancelled = cancel != FALSE; return S_OK; });
        response.on(&ICoreWebView2BasicAuthenticationResponse::put_UserName, [this](LPCWSTR text) { given = QString::fromWCharArray(text) + u':'; return S_OK; });
        response.on(&ICoreWebView2BasicAuthenticationResponse::put_Password, [this](LPCWSTR text) { given += QString::fromWCharArray(text); return S_OK; });
        edge.event([&] { edge.passwordRequested->Invoke(edge.page.as<ICoreWebView2>(), args.as<Args>()); });
    }
    /** Refused, and nobody waits any more. */
    bool isRefused() const
    {
        return isCancelled == true && waits.calls(&ICoreWebView2Deferral::Complete) == args.calls(&ICoreWebView2BasicAuthenticationRequestedEventArgs::GetDeferral);
    }

    Fake args;
    Fake waits;
    Fake response;
    std::optional<bool> isCancelled;
    QString given;
};

/** A page in a window that does with it what the program does: it lies behind words until it has come, and is taken out once it has failed. */
struct Opened
{
    explicit Opened(Edge& of) : edge(of)
    {
        edge.page.on(&ICoreWebView2::Navigate, [](LPCWSTR) { return S_OK; });
        edge.page.gives(&ICoreWebView2::get_Source, Address);
        view.widget()->setParent(&window);
        view.widget()->hide();                              // Or it would be shown with the window.
        window.show();
        QObject::connect(&view, &WebView::loadingChanged, &window, [this](bool on) { isLoading = on; });
        QObject::connect(&view, &WebView::navigationCommitted, &window, [this] { ++documents; view.widget()->show(); });
        QObject::connect(&view, &WebView::loadFailed, &window, [this](LoadFailure, const QString& message)
        {
            failures.append(message);
            view.widget()->setParent(nullptr);
        });
        view.load(QUrl(QString::fromWCharArray(Address)));
    }
    ~Opened() { view.widget()->setParent(nullptr); }

    bool isThere() { return QTest::qWaitFor([&] { return edge.page.calls(&ICoreWebView2::Navigate) == 1; }); }
    SignInDialog* box() { return view.widget()->findChild<SignInDialog*>(); }
    void answer(const QString& word)
    {
        for (QLineEdit* const field : box()->findChildren<QLineEdit*>()) { field->setText(word); }
        box()->accept();
    }
    Asking& serverAsks() { return asked.emplace_back(edge, L"https://edge.invalid/mail", L"Basic realm=\"mail\""); }

    Edge& edge;
    std::list<Asking> asked; ///< Longer there than the page, which may still have an answer for them.
    QTemporaryDir folder;
    Delegate delegate;
    QWidget window;
    View view { std::make_shared<Runtime>(Edge::loader(), folder.path()), QString::fromWCharArray(Profile), Service {}, delegate };
    bool isLoading = false;
    int documents = 0;
    QStringList failures;
};

/** Every profile is there as soon as somebody asks. */
struct Store final : ProfileStore
{
    void run(Task, const QString&, Answer answer) override { QTimer::singleShot(0, qApp, [answer = std::move(answer)] { answer({}); }); }
    void stop(const QString&) override {}
    bool canGoBack(const QString&) const override { return false; }
    void proved(const QString&) override {}
    QStringList inTheClear() const override { return {}; }
    void found(const QString&, const QString&) override {}
    int putAwayAfterMs() const override { return 600'000; }
    int settleAfterMs() const override { return 600'000; }
};

constexpr auto New = COREWEBVIEW2_NAVIGATION_KIND_NEW_DOCUMENT;
constexpr auto Again = COREWEBVIEW2_NAVIGATION_KIND_RELOAD;
constexpr auto Yes = L"{\"result\":{\"type\":\"number\",\"value\":1}}"; ///< What a page answers that has drawn.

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
    void pageEnds_data();
    void pageEnds();
    void aBrowserThatBreaksIsToldOnce_data();
    void aBrowserThatBreaksIsToldOnce();
    void aReloadSendsNoFormUnasked();
    void profileIsDeleted();
    void theFolderIsForUsAlone();
    void drawsWithoutTheGraphicsCardWhenTold();
    void aNewBrowserOpensNothingByItself();
    void nobodyAsksForAPageWhileTheLastBrowserEnds_data();
    void nobodyAsksForAPageWhileTheLastBrowserEnds();
    void theFirstPageWaitsUntilTheListIsEmpty_data();
    void theFirstPageWaitsUntilTheListIsEmpty();
    void aTakenFolderIsWaitedFor_data();
    void aTakenFolderIsWaitedFor();
    void nobodyDeletesInATakenFolder();
    void aFolderThatStaysTakenIsNoReasonToGiveUp();
    void aTypedPasswordIsSent();
    void aPasswordIsNotAskedForAnybody();
    void saysWhenThePageHasDrawn();
    void anEmptyPageOfEdgesNeverGetsWhite();
    void theQuestionComesWhateverEdgeSaysFirst_data();
    void theQuestionComesWhateverEdgeSaysFirst();
    void anErrorWithoutAPageIsTold();
    void wrongPasswordsEndWithThePageOfTheServer();
    void aReloadKeepsTheQuestion();
    void theQuestionGoesWithItsPage();
    void theQuestionComesBackWithTheDock();
    void theBoxOfAPageGoesWithItsWindowAndNotWithAFilm();
    void aBoxThatIsDestroyedIsANo();
    void aPageIsMutedBeforeItGoesAnywhere();
    void aCheckTakesNoHeldCookiesForASignOut();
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
    Fake ended;
    Fake left;
    ComPtr<ICoreWebView2FrameDestroyedEventHandler> handler;
    ended.tells(&ICoreWebView2Frame::add_Destroyed, handler);
    left.on(&ICoreWebView2Frame::add_Destroyed, [](auto*...) { return S_OK; });
    GuestFrames frames;
    frames.add(ended.as<ICoreWebView2Frame>());
    frames.add(left.as<ICoreWebView2Frame>());
    QVERIFY(handler && ended.isHeld() && left.isHeld());

    ended.watch();
    left.watch();
    handler->Invoke(ended.as<ICoreWebView2Frame>(), nullptr);
    QVERIFY(ended.isHeld());
    QTRY_VERIFY(!ended.isHeld());
    QVERIFY(left.isHeld());
    frames.clear();
    QVERIFY(!left.isHeld());
    QCOMPARE(ended.calls() + left.calls(), 0);
#endif
}

void TestEdge::pageClosesItsNotification()
{
#ifdef Q_OS_WIN
    Fake first;
    Fake second;
    ComPtr<ICoreWebView2NotificationCloseRequestedEventHandler> handler;
    first.tells(&ICoreWebView2Notification::add_CloseRequested, handler);
    NotificationList shown;
    const WebNotification known = shown.take(first.as<ICoreWebView2Notification>(), {});
    QVERIFY(handler);

    first.watch();
    handler->Invoke(first.as<ICoreWebView2Notification>(), nullptr);
    QVERIFY(first.isHeld());
    known.click(); // The toast may still be on the screen.
    known.close();
    shown.take(second.as<ICoreWebView2Notification>(), {});
    QVERIFY(!first.isHeld());
    QCOMPARE(first.calls(), 0); // Edge knows.

    second.watch();
    shown.forget(); // The browser has gone.
    QVERIFY(!second.isHeld());
    QCOMPARE(second.calls(), 0);
#endif
}

void TestEdge::notificationIsReportedOnce()
{
#ifdef Q_OS_WIN
    Fake clicked;
    Fake open;
    {
        NotificationList shown;
        const WebNotification known = shown.take(clicked.as<ICoreWebView2Notification>(), {});
        known.click();
        known.click();
        known.close();
        shown.take(open.as<ICoreWebView2Notification>(), {});
    }
    QCOMPARE(clicked.calls(&ICoreWebView2Notification::ReportClicked), 1);
    QCOMPARE(clicked.calls(&ICoreWebView2Notification::ReportClosed), 1);
    QCOMPARE(open.calls(&ICoreWebView2Notification::ReportClosed), 1); // With its page.
    QVERIFY(!clicked.isHeld() && !open.isHeld());
#endif
}

void TestEdge::pageEnds_data()
{
#ifdef Q_OS_WIN
    using Kinds = QList<COREWEBVIEW2_PROCESS_FAILED_KIND>;
    constexpr auto Own = COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED;
    constexpr auto Browser = COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED;
    QTest::addColumn<Kinds>("processes");
    QTest::addColumn<bool>("atOnce"); // The view goes before it can say anything.
    QTest::newRow("with its view") << Kinds {} << true;
    QTest::newRow("with its own process") << Kinds { Own } << false;
    QTest::newRow("with its browser") << Kinds { Browser } << false;
    QTest::newRow("with its own process and then its browser") << Kinds { Own, Browser } << false;
    QTest::newRow("with its browser, and at once its view") << Kinds { Browser } << true;
#endif
}

void TestEdge::pageEnds()
{
#ifdef Q_OS_WIN
    QFETCH(QList<COREWEBVIEW2_PROCESS_FAILED_KIND>, processes);
    QFETCH(bool, atOnce);
    const bool isLost = processes.contains(COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED);
    QTemporaryDir folder;
    Edge edge;
    Delegate delegate;
    auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path());
    Service service;
    service.name = u"Edge"_s;
    auto view = std::make_unique<View>(runtime, QString::fromWCharArray(Profile), service, delegate);
    int told = 0;
    connect(view.get(), &WebView::rendererGone, this, [&told] { ++told; });
    view->widget()->show(); // Or its box would be answered at once.
    view->load(QUrl(QString::fromWCharArray(Address)));
    QTRY_COMPARE(edge.page.calls(&ICoreWebView2::Navigate), 1);
    edge.pageAsks();
    view->queryGuestState(true, 2000, [](const GuestState&) {});
    QTRY_COMPARE(edge.downloadWaits.calls(&ICoreWebView2Deferral::Complete), 1);
    QTRY_VERIFY(!delegate.answers.empty());
    QCoreApplication::processEvents();
    QCOMPARE(edge.questionWaits.calls() + edge.boxWaits.calls(), 0);
    for (const Fake* const one : { &edge.controller, &edge.page, &edge.frame, &edge.notification, &edge.download, &edge.question, &edge.box })
    {
        QVERIFY(one->isHeld());
    }

    for (Fake* const one : edge.ofThePage()) { one->watch(); }
    if (isLost) { QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"^"_s + QLatin1StringView(BrowserBroke))); }
    for (const auto process : std::as_const(processes)) { edge.processEnds(process); }
    if (isLost) { edge.answer(E_FAIL); }
    QCOMPARE(edge.calls(), 0);
    if (!atOnce) { QTRY_COMPARE(told, 1); }
    view.reset();
    const int answers = isLost ? 0 : 1; // After its browser nobody waits for one.
    QCOMPARE(edge.questionWaits.calls(&ICoreWebView2Deferral::Complete), answers);
    QCOMPARE(edge.boxWaits.calls(&ICoreWebView2Deferral::Complete), answers);
    QCOMPARE(edge.notification.calls(&ICoreWebView2Notification::ReportClosed), answers);

    // After its own process it waits for the next page of its profile.
    if (processes.isEmpty() || isLost) { QTRY_COMPARE((edge.answer(S_OK), edge.controller.calls(&ICoreWebView2Controller::Close)), 1); }
    if (isLost) { QCOMPARE(edge.calls(), 1); }
    runtime.reset();
    QCOMPARE(edge.controller.calls(&ICoreWebView2Controller::Close), 1);
    QVERIFY(!edge.wasClosedInEvent);
    for (const Fake* const one : edge.ofThePage()) { QVERIFY(!one->isHeld()); }
#endif
}

void TestEdge::aBrowserThatBreaksIsToldOnce_data()
{
    QTest::addColumn<bool>("isSlept"); // Its page was put to sleep before, so only the environment is left to report it.
    QTest::addColumn<bool>("pageFirst");
    QTest::addColumn<bool>("isWell");
    QTest::newRow("first the page says so") << false << true << false;
    QTest::newRow("last the page says so") << false << false << false;
    QTest::newRow("after its last page was closed") << true << false << false;
    QTest::newRow("as it should, after its last page was closed") << true << false << true;
}

/** The tests with a real Edge have nothing but this line to tell them that the program had to open its pages anew. */
void TestEdge::aBrowserThatBreaksIsToldOnce()
{
#ifdef Q_OS_WIN
    QFETCH(const bool, isSlept);
    QFETCH(const bool, pageFirst);
    QFETCH(const bool, isWell);
    const QString begins = u"^Edge's main process ended by itself \\(process 4711\\), "_s;
    QTest::failOnWarning();
    QTemporaryDir folder;
    Edge edge;
    edge.page.on(&ICoreWebView2::Navigate, [](LPCWSTR) { return S_OK; });
    Delegate delegate;
    const auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path());
    auto view = std::make_unique<View>(runtime, QString::fromWCharArray(Profile), Service {}, delegate);
    view->load(QUrl(QString::fromWCharArray(Address)));
    QTRY_COMPARE(edge.page.calls(&ICoreWebView2::Navigate), 1);
    if (isSlept)
    {
        view.reset();
        QTRY_COMPARE((edge.answer(S_OK), edge.controller.calls(&ICoreWebView2Controller::Close)), 1);
    }
    if (!isWell)
    {
        const QString closed = isSlept ? u"\\d+ ms after a page of app-edge was closed$"_s : u"before any page was closed$"_s;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(begins + closed));
    }
    if (pageFirst) { edge.processEnds(COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED); }
    edge.browserEnds(isWell ? COREWEBVIEW2_BROWSER_PROCESS_EXIT_KIND_NORMAL : COREWEBVIEW2_BROWSER_PROCESS_EXIT_KIND_FAILED);
    QCoreApplication::processEvents();                      // Our part of that is queued.
    if (!isSlept && !pageFirst) { edge.processEnds(COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED); }
    QCoreApplication::processEvents();
#endif
}

/** Edge's own Reload() is never called: it may ask with a box that a page in the background waits for. */
void TestEdge::aReloadSendsNoFormUnasked()
{
#ifdef Q_OS_WIN
    QTemporaryDir folder;
    Edge edge;
    edge.page.on(&ICoreWebView2::Navigate, [](LPCWSTR) { return S_OK; });
    Delegate delegate;
    const auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path());
    View view(runtime, QString::fromWCharArray(Profile), Service {}, delegate);
    QList<bool> held;
    connect(&view, &WebView::formHeld, this, [&held](bool bypassCache) { held.append(bypassCache); });
    view.load(QUrl(QString::fromWCharArray(Address)));
    QTRY_COMPARE(edge.page.calls(&ICoreWebView2::Navigate), 1);
    const auto reloads = [&edge] { return edge.sent.filter(u"Page.reload"_s); };
    QVERIFY(edge.mayGo(New, true));                         // The form is sent for the first time.

    view.reload(false);
    QVERIFY(!edge.mayGo(Again, true));
    QVERIFY(held.isEmpty());                                // Edge waits while an event runs.
    QTRY_COMPARE(held, QList<bool> { false });
    view.reloadWithForm(false);
    QVERIFY(edge.mayGo(Again, true));
    view.reload(true);
    QVERIFY(edge.mayGo(New, true));                         // The page was faster with a form of its own.
    QVERIFY(!edge.mayGo(Again, true));
    QTRY_COMPARE(held, (QList<bool> { false, true }));
    QVERIFY(edge.mayGo(Again, true));                       // Not ours, but from Edge's menu or the page itself.
    view.reload(false);
    QVERIFY(edge.mayGo(Again, false));
    QCoreApplication::processEvents();
    QCOMPARE(held.size(), 2);

    // Whoever stays has ended that reload. One of the page's own, much later, is not taken for it.
    QWidget window;
    view.widget()->setParent(&window);
    view.widget()->show();
    window.show();
    view.reload(false);
    edge.box.gives(&ICoreWebView2ScriptDialogOpeningEventArgs::get_Kind, COREWEBVIEW2_SCRIPT_DIALOG_KIND_BEFOREUNLOAD);
    edge.event([&] { edge.scriptDialogOpening->Invoke(edge.page.as<ICoreWebView2>(), edge.box.as<ICoreWebView2ScriptDialogOpeningEventArgs>()); });
    QPointer<Box> stay;
    QTRY_VERIFY(stay = view.widget()->findChild<Box*>());
    stay->done(0);
    QTRY_VERIFY(!stay);
    QVERIFY(edge.mayGo(Again, true));
    QCoreApplication::processEvents();
    QCOMPARE(held.size(), 2);
    view.widget()->setParent(nullptr);

    const QString plain = u"Page.reload {\"ignoreCache\":false}"_s;
    QCOMPARE(reloads(), (QStringList { plain, plain, u"Page.reload {\"ignoreCache\":true}"_s, plain, plain }));
    QCOMPARE(edge.page.calls(&ICoreWebView2::Reload), 0);
    // Nothing has been answered yet. The keeper of the session may have asked for its cookies after this.
    edge.unanswered = { edge.unanswered.at(static_cast<std::size_t>(edge.sent.lastIndexOf(plain))) };
    edge.answer(E_FAIL);                                    // Better than nothing.
    QCOMPARE(edge.page.calls(&ICoreWebView2::Reload), 1);
#endif
}

void TestEdge::profileIsDeleted()
{
#ifdef Q_OS_WIN
    QTemporaryDir folder;
    Edge edge;
    const auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path());
    int done = 0;
    const ProfileEraser eraser(runtime, QString::fromWCharArray(Profile), ProfileEraser::Way::Delete,
                               [&done](bool ok) { done += ok ? 1 : 100; });
    QTRY_COMPARE(edge.profile.calls(&ICoreWebView2Profile8::Delete), 1);

    for (Fake* const one : edge.ofThePage()) { one->watch(); }
    edge.event([&] { edge.profileDeleted->Invoke(edge.profile.as<ICoreWebView2Profile>(), nullptr); });
    QVERIFY(edge.profile.isHeld() && edge.controller.isHeld());
    QCOMPARE(edge.calls(), 0);
    QTRY_COMPARE(done, 1);
    QTRY_VERIFY(!edge.controller.isHeld());
    QVERIFY(!edge.profile.isHeld());
    QCOMPARE(edge.calls(), 1); // Its page is closed.
#endif
}

void TestEdge::theFolderIsForUsAlone()
{
#ifdef Q_OS_WIN
    QTemporaryDir folder;
    Edge edge;
    for (const Guest guest : { Guest::No, Guest::Yes })
    {
        Runtime runtime(Edge::loader(), folder.path(), nullptr, guest);
        runtime.requestEnvironment();
        QVERIFY(runtime.hasEnvironment());
        QCOMPARE(edge.isForUsAlone, guest == Guest::No);
        QVERIFY(edge.switches.contains(u"--auth-server-allowlist=comms-hub.invalid"_s)); // Nobody gets the account of Windows unasked.
        QVERIFY(edge.switches.contains(u"--disable-features=msWebView2EnableMinimalWindow"_s)); // Closing a page could end Edge.
        QVERIFY(!edge.switches.contains(u"gpu"_s));
    }
#endif
}

void TestEdge::drawsWithoutTheGraphicsCardWhenTold()
{
    const auto refuses = [](std::initializer_list<const char*> words)
    {
        return hub::refusesGraphicsCard(static_cast<int>(words.size()), std::data(words));
    };
    QVERIFY(refuses({ "hub", "--no-gpu" }));
    QVERIFY(refuses({ "hub", "--profile-dir", "x", "--no-gpu" }));
    QVERIFY(!refuses({ "hub", "--profile-dir", "--no-gpu" }));
    QVERIFY(!refuses({ "--no-gpu" }));
    QVERIFY(!refuses({ "hub", "--no-gpus", "no-gpu" }));
#ifdef Q_OS_WIN
    QTemporaryDir folder;
    Edge edge;
    const auto restore = qScopeGuard([] { drawWithoutGraphicsCard(false); });
    drawWithoutGraphicsCard(true);
    Runtime runtime(Edge::loader(), folder.path());
    runtime.requestEnvironment();
    QVERIFY(runtime.hasEnvironment());
    QVERIFY(edge.switches.endsWith(u" --disable-gpu"_s));
    QVERIFY(edge.switches.contains(u"--auth-server-allowlist=comms-hub.invalid "_s)); // All others are still there.
#endif
}

/** Edge opens what the last one had open when somebody ended it by force, an encrypted profile too (tests/lab/disk_lab.cpp, question C). */
void TestEdge::aNewBrowserOpensNothingByItself()
{
#ifdef Q_OS_WIN
    QTemporaryDir folder;
    const QString inside = folder.filePath(u"EBWebView/"_s);
    const QByteArray before = R"({"profile":{"last_active_profiles":["one","two"],"last_used":"two"}})";
    const QByteArray after = R"({"profile":{"last_active_profiles":[],"last_used":""}})";
    QVERIFY(QDir().mkpath(inside));
    const auto crash = [&] { QFile file(inside + u"Local State"_s); return file.open(QIODevice::WriteOnly) && file.write(before) == before.size(); };
    const auto list = [&] { QFile file(inside + u"Local State"_s); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray(); };
    const auto running = [&]
    {
        return CreateFileW(QDir::toNativeSeparators(inside + u"lockfile"_s).toStdWString().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    };
    Edge edge;
    Runtime runtime(Edge::loader(), folder.path());

    QVERIFY(crash());
    const HANDLE other = running();
    QVERIFY(other != INVALID_HANDLE_VALUE);
    runtime.requestEnvironment();
    QVERIFY(runtime.hasEnvironment());
    QCOMPARE(list(), before);                               // The one that is running writes there.
    CloseHandle(other);
    Runtime next(Edge::loader(), folder.path());
    next.requestEnvironment();
    QCOMPARE(list(), after);

    // Ended by force after its last page, so nobody makes a new environment.
    QVERIFY(crash());
    const auto browser = runtime.browser();
    QVERIFY(browser);
    bool isMade = false;
    runtime.open(browser, QString::fromWCharArray(Profile), ProfileKeeper::Purpose::Page, [&isMade](long, ICoreWebView2Controller*) { isMade = true; });
    QTRY_VERIFY(isMade);
    QCOMPARE(list(), after);
#endif
}

void TestEdge::nobodyAsksForAPageWhileTheLastBrowserEnds_data()
{
    QTest::addColumn<bool>("isEncrypted");
    QTest::newRow("encrypted") << true;
    QTest::newRow("not encrypted") << false;
}

/**
 * In its last moments a browser takes no page any more, but still has its lock file. Whoever asks for a page then gets a new browser, and that opens
 * what the last one had open. It makes an encrypted profile anew and keeps it. Without encryption that profile is there, and nobody has to wait.
 */
void TestEdge::nobodyAsksForAPageWhileTheLastBrowserEnds()
{
#ifdef Q_OS_WIN
    QFETCH(const bool, isEncrypted);
    QTemporaryDir folder;
    const QString inside = folder.filePath(u"EBWebView/"_s);
    QVERIFY(QDir().mkpath(inside));
    QFile state(inside + u"Local State"_s);
    QVERIFY(state.open(QIODevice::WriteOnly) && state.write(R"({"profile":{"last_active_profiles":[],"last_used":"another"}})") > 0);
    state.close();
    // As Chromium has it.
    const HANDLE last = CreateFileW(QDir::toNativeSeparators(inside + u"lockfile"_s).toStdWString().c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                    CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    QVERIFY(last != INVALID_HANDLE_VALUE);

    Store store;
    Edge edge;
    Runtime runtime(Edge::loader(), folder.path(), isEncrypted ? &store : nullptr);
    runtime.requestEnvironment();
    QVERIFY(runtime.hasEnvironment());
    std::optional<HRESULT> made;
    runtime.open(runtime.browser(), QString::fromWCharArray(Profile), ProfileKeeper::Purpose::Page, [&made](HRESULT result, ICoreWebView2Controller*) { made = result; });
    QTest::qWait(700);
    const int asked = edge.environment.calls(&ICoreWebView2Environment10::CreateCoreWebView2ControllerWithOptions);
    CloseHandle(last);
    QCOMPARE(asked, isEncrypted ? 0 : 1);
    QTRY_COMPARE(made, S_OK);
    QCOMPARE(edge.environment.calls(&ICoreWebView2Environment10::CreateCoreWebView2ControllerWithOptions), 1);
    QVERIFY(state.open(QIODevice::ReadOnly));
    QCOMPARE(state.readAll().contains("another"), !isEncrypted);
#endif
}

void TestEdge::theFirstPageWaitsUntilTheListIsEmpty_data()
{
#ifdef Q_OS_WIN
    QTest::addColumn<DWORD>("share");
    QTest::addColumn<bool>("isGivenBack");
    QTest::newRow("it can be read") << DWORD { FILE_SHARE_READ } << true;
    QTest::newRow("it cannot be read") << DWORD { 0 } << true;
    QTest::newRow("it is never given back") << DWORD { FILE_SHARE_READ } << false;
#endif
}

/** The last browser has gone, and a virus scanner has the file with what it had open. */
void TestEdge::theFirstPageWaitsUntilTheListIsEmpty()
{
#ifdef Q_OS_WIN
    QFETCH(const DWORD, share);
    QFETCH(const bool, isGivenBack);
    QTemporaryDir folder;
    QVERIFY(QDir().mkpath(folder.filePath(u"EBWebView"_s)));
    QFile state(folder.filePath(u"EBWebView/Local State"_s));
    QVERIFY(state.open(QIODevice::WriteOnly) && state.write(R"({"profile":{"last_active_profiles":["another"],"last_used":"another"}})") > 0);
    state.close();
    const HANDLE scanner = CreateFileW(QDir::toNativeSeparators(state.fileName()).toStdWString().c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr);
    QVERIFY(scanner != INVALID_HANDLE_VALUE);
    auto release = qScopeGuard([scanner] { CloseHandle(scanner); });

    Store store;
    Edge edge;
    Runtime runtime(Edge::loader(), folder.path(), &store);
    runtime.requestEnvironment();
    QVERIFY(runtime.hasEnvironment());
    std::optional<HRESULT> made;
    runtime.open(runtime.browser(), QString::fromWCharArray(Profile), ProfileKeeper::Purpose::Page, [&made](HRESULT result, ICoreWebView2Controller*) { made = result; });
    QTest::qWait(700);
    QCOMPARE(edge.environment.calls(&ICoreWebView2Environment10::CreateCoreWebView2ControllerWithOptions), 0);
    if (isGivenBack)
    {
        release.dismiss();
        CloseHandle(scanner);
    }
    QTRY_COMPARE(made, S_OK);
    QCOMPARE(edge.environment.calls(&ICoreWebView2Environment10::CreateCoreWebView2ControllerWithOptions), 1);
    QVERIFY(state.open(QIODevice::ReadOnly));
    QCOMPARE(state.readAll().contains("another"), !isGivenBack);
#endif
}

void TestEdge::aTakenFolderIsWaitedFor_data()
{
#ifdef Q_OS_WIN
    QTest::addColumn<int>("environments");
    QTest::addColumn<int>("pages");
    QTest::addColumn<HRESULT>("refusal");
    QTest::newRow("by a browser that has it for itself") << 0 << 3 << HRESULT(E_UNEXPECTED);
    QTest::newRow("by one with other switches") << 0 << 3 << HRESULT_FROM_WIN32(ERROR_INVALID_STATE);
    QTest::newRow("by one in its last moments") << 0 << 3 << HRESULT_FROM_WIN32(ERROR_BUSY);
    QTest::newRow("said before there is any page") << 3 << 0 << HRESULT(E_UNEXPECTED);
#endif
}

/** The Edge of a program that has crashed ends a moment later, and until then it has the folder. */
void TestEdge::aTakenFolderIsWaitedFor()
{
#ifdef Q_OS_WIN
    QFETCH(int, environments);
    QFETCH(int, pages);
    QTemporaryDir folder;
    Edge edge;
    edge.environmentRefusals = environments;
    edge.pageRefusals = pages;
    QFETCH(const HRESULT, refusal);
    edge.refusal = refusal;
    edge.page.on(&ICoreWebView2::Navigate, [](LPCWSTR) { return S_OK; });
    Delegate delegate;
    const auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path());
    View view(runtime, QString::fromWCharArray(Profile), Service {}, delegate);
    int failures = 0;
    connect(&view, &WebView::loadFailed, this, [&failures] { ++failures; });
    view.load(QUrl(QString::fromWCharArray(Address)));
    QTRY_COMPARE(edge.page.calls(&ICoreWebView2::Navigate), 1);
    QCOMPARE(failures, 0);
    QCOMPARE(edge.environments, 4);                         // A new one each time: the old one belongs to a browser that is going.
#endif
}

void TestEdge::nobodyDeletesInATakenFolder()
{
#ifdef Q_OS_WIN
    QTemporaryDir folder;
    Edge edge;
    edge.pageRefusals = 2;
    const auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path());
    int done = 0;
    const ProfileEraser eraser(runtime, QString::fromWCharArray(Profile), ProfileEraser::Way::Delete, [&done](bool ok) { done += ok ? 1 : 100; });
    QTRY_COMPARE(edge.profile.calls(&ICoreWebView2Profile8::Delete), 1);
    QCOMPARE(done, 0);
    edge.event([&] { edge.profileDeleted->Invoke(edge.profile.as<ICoreWebView2Profile>(), nullptr); });
    QTRY_COMPARE(done, 1);
#endif
}

/** The app is told that somebody has its data, and tries again soon. One without patience shows it, so that this takes no quarter of a minute. */
void TestEdge::aFolderThatStaysTakenIsNoReasonToGiveUp()
{
#ifdef Q_OS_WIN
    for (const bool isSaidAtOnce : { false, true })
    {
        QTemporaryDir folder;
        Edge edge;
        (isSaidAtOnce ? edge.environmentRefusals : edge.pageRefusals) = 1;
        Delegate delegate;
        const auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path(), nullptr, Guest::Yes);
        View view(runtime, QString::fromWCharArray(Profile), Service {}, delegate);
        QList<LoadFailure> failures;
        connect(&view, &WebView::loadFailed, this, [&failures](LoadFailure kind, const QString&) { failures.append(kind); });
        view.load(QUrl(QString::fromWCharArray(Address)));
        QTRY_COMPARE(failures, QList<LoadFailure> { LoadFailure::InUse });
        view.load(QUrl(QString::fromWCharArray(Address)));
        QTRY_COMPARE(edge.page.calls(&ICoreWebView2::Navigate), 1);
    }
#endif
}

void TestEdge::aTypedPasswordIsSent()
{
#ifdef Q_OS_WIN
    QTemporaryDir folder;
    Edge edge;
    edge.page.on(&ICoreWebView2::Navigate, [](LPCWSTR) { return S_OK; });
    Delegate delegate;
    const auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path());
    Service service;
    service.name = u"Office"_s;
    View view(runtime, QString::fromWCharArray(Profile), service, delegate);
    view.widget()->show();
    view.load(QUrl(QString::fromWCharArray(Address)));
    QTRY_COMPARE(edge.page.calls(&ICoreWebView2::Navigate), 1);
    QVERIFY(edge.mayGo(COREWEBVIEW2_NAVIGATION_KIND_NEW_DOCUMENT, false));
    const auto box = [&view] { return view.widget()->findChild<SignInDialog*>(); };
    const auto type = [](SignInDialog* into, const QString& user, const QString& password)
    {
        for (QLineEdit* const field : into->findChildren<QLineEdit*>()) { field->setText(field->echoMode() == QLineEdit::Password ? password : user); }
    };
    {
        Asking first(edge, L"https://edge.invalid/mail", L"NTLM");
        Asking second(edge, L"https://edge.invalid/picture", L"NTLM");
        QVERIFY(!box());                                    // Edge waits while an event runs.
        QTRY_VERIFY(box());
        QVERIFY2(box()->text().contains(u"https://edge.invalid"_s), qPrintable(box()->text()));
        QVERIFY2(box()->detail().contains(u"Office"_s) && box()->detail().contains(u"password of Windows"_s), qPrintable(box()->detail()));
        QVERIFY(!box()->detail().contains(u"not encrypted"_s));
        QVERIFY(!first.isCancelled && !second.isCancelled);
        type(box(), u"office\\ann"_s, u"secret"_s);
        QCOMPARE(view.widget()->findChildren<SignInDialog*>().size(), 1);
        box()->accept();
        QTRY_COMPARE(second.waits.calls(&ICoreWebView2Deferral::Complete), 1);
        for (const Asking* const one : { &first, &second })
        {
            QCOMPARE(one->isCancelled, false);
            QCOMPARE(one->given, u"office\\ann:secret"_s);
            QCOMPARE(one->waits.calls(&ICoreWebView2Deferral::Complete), 1);
        }
        QTRY_VERIFY(!box());
    }
    {
        // Nothing typed: Edge would ask with a box of its own.
        Asking again(edge, L"https://edge.invalid/mail", L"Basic realm=\"mail\"");
        QTRY_VERIFY(box());
        QVERIFY(!box()->detail().contains(u"Windows"_s));
        box()->accept();
        QTRY_VERIFY(again.isRefused());
        QTRY_VERIFY(!box());
    }
    Asking last(edge, L"https://edge.invalid/mail", L"Basic realm=\"mail\"");
    QTRY_VERIFY(box());
    box()->reject();
    QTRY_VERIFY(last.isRefused());
    QTRY_VERIFY(!box());
    Asking tooMany(edge, L"https://edge.invalid/mail", L"Basic realm=\"mail\"");
    QTRY_VERIFY(tooMany.isRefused());
    QVERIFY(!box());
#endif
}

void TestEdge::aPasswordIsNotAskedForAnybody()
{
#ifdef Q_OS_WIN
    QTemporaryDir folder;
    Edge edge;
    edge.page.on(&ICoreWebView2::Navigate, [](LPCWSTR) { return S_OK; });
    Delegate delegate;
    const auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path());
    View view(runtime, QString::fromWCharArray(Profile), Service {}, delegate);
    view.load(QUrl(QString::fromWCharArray(Address)));
    QTRY_COMPARE(edge.page.calls(&ICoreWebView2::Navigate), 1);
    QVERIFY(edge.mayGo(COREWEBVIEW2_NAVIGATION_KIND_NEW_DOCUMENT, false));
    const auto box = [&view] { return view.widget()->findChild<SignInDialog*>(); };

    const Asking unseen(edge, Address, L"NTLM");
    QVERIFY(unseen.isRefused());
    view.widget()->show();
    const Asking stranger(edge, L"https://other.invalid/picture", L"NTLM");
    QVERIFY(stranger.isRefused());
    const Asking nobody(edge, L"", L"NTLM");
    QVERIFY(nobody.isRefused());
    QCoreApplication::processEvents();
    QVERIFY(!box());

    // The page goes while its box is open.
    const Asking open(edge, Address, L"NTLM");
    QTRY_VERIFY(box());
    edge.processEnds(COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED);
    QTRY_VERIFY(!box());
    QVERIFY(open.isRefused());
#endif
}

/** Until then the page before it lies over it, which may not lose its picture either. */
void TestEdge::saysWhenThePageHasDrawn()
{
#ifdef Q_OS_WIN
    QTemporaryDir folder;
    Edge edge;
    Delegate delegate;
    QList<COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL> levels;
    edge.page.on(&ICoreWebView2_19::put_MemoryUsageTargetLevel, [&](COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL level) { levels.append(level); return S_OK; });
    auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path());
    Service service;
    auto view = std::make_unique<View>(runtime, QString::fromWCharArray(Profile), service, delegate);
    auto* const page = qobject_cast<NativePage*>(view->widget());
    QVERIFY(page);
    int drawn = 0;
    connect(page, &NativePage::drawn, this, [&drawn] { ++drawn; });
    view->load(QUrl(QString::fromWCharArray(Address)));
    QTRY_COMPARE(edge.page.calls(&ICoreWebView2::Navigate), 1);

    const auto asked = [&] { return edge.sent.filter(u"requestAnimationFrame(next)"_s).size(); };
    QCOMPARE(asked(), 0);
    page->show();
    QCOMPARE(asked(), 1);
    QVERIFY(edge.sent.filter(u"requestAnimationFrame(next)"_s).constFirst().contains(u"\"awaitPromise\":true"_s));
    QCOMPARE(drawn, 0);
    edge.answer(S_OK, Yes);
    QCOMPARE(drawn, 1);

    page->hide();
    page->show();
    page->hide();
    edge.answer(S_OK, Yes);                                 // Nothing of it is on the screen.
    QCOMPARE(drawn, 1);
    page->show();
    edge.answer(S_OK);                                      // Its document has gone in the meantime.
    QCOMPARE(drawn, 1);
    QCOMPARE(asked(), 3);

    // A page that was busy at first: its picture may come after its third frame.
    page->hide();
    page->show();
    QTest::qWait(150);
    edge.answer(S_OK, Yes);
    QCOMPARE(drawn, 1);
    QTRY_COMPARE(drawn, 2);
    page->hide();
    page->show();
    QTest::qWait(150);
    edge.answer(S_OK, Yes);
    page->hide();
    page->show();                                           // For this time it has not answered yet.
    QTest::qWait(200);
    QCOMPARE(drawn, 2);

    levels.clear();
    page->setEnabled(false);                                // Another page comes, and this one is seen for a moment longer.
    view->setPace(Pace::Hidden);
    QVERIFY(!levels.contains(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW));
    page->hide();
    page->setEnabled(true);
    QCOMPARE(levels.constLast(), COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW);
    view->setPace(Pace::Full);
    QCOMPARE(levels.constLast(), COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL);
    view.reset();
    runtime.reset();
#endif
}

/** It is no document: nothing will ever draw in it, and white would lie beside the question for a password. */
void TestEdge::anEmptyPageOfEdgesNeverGetsWhite()
{
#ifdef Q_OS_WIN
    const QColor shell = QGuiApplication::palette().color(QPalette::Window);
    QVERIFY(shell != QColor(Qt::white));
    Edge edge;
    QColor ground;
    edge.controller.on(&ICoreWebView2Controller2::put_DefaultBackgroundColor, [&](COREWEBVIEW2_COLOR c)
    {
        ground = QColor(c.R, c.G, c.B);
        return S_OK;
    });
    Opened page(edge);
    QVERIFY2(page.isThere(), qPrintable(page.failures.join(u'\n')));
    const auto turnsWhite = [&](int within) { return QTest::qWaitFor([&] { edge.answer(S_OK, Yes); return ground == QColor(Qt::white); }, within); };

    QVERIFY(edge.mayGo(New, false));
    edge.documentComes(false);
    edge.navigationEnds(401);                               // A site's own page to sign in on may come with this number too.
    QCOMPARE(ground, shell);
    QVERIFY(turnsWhite(3000));

    // Loaded again, and now the server wants a password.
    QVERIFY(edge.mayGo(Again, false));
    QCOMPARE(ground, QColor(Qt::white));                    // Its words may be dark, and Edge has not asked for anything yet.
    edge.documentComes(true);
    QCOMPARE(ground, shell);
    edge.navigationEnds(401);
    page.serverAsks();
    QTRY_VERIFY(page.box());
    page.window.showMinimized();
    QTest::qWait(50);
    page.window.showNormal();
    QVERIFY(!turnsWhite(400));

    // After a no the server's own words come, and white belongs below them as soon as they are there.
    page.box()->reject();
    QVERIFY(edge.mayGo(Again, false));
    edge.documentComes(false);
    edge.navigationEnds(401);
    QCOMPARE(ground, shell);
    edge.sent.clear();
    QVERIFY(turnsWhite(3000));
    QVERIFY(edge.sent.join(u'\n').contains(u"(!performance.getEntriesByType('paint').length)"_s)); // What the last document drew does not count.

    // Loaded again it asks again. The ground is there before Edge's page, and white once more when the loading is stopped.
    QVERIFY(edge.mayGo(Again, false));
    QCOMPARE(ground, shell);
    edge.navigationEnds(0);
    QVERIFY(turnsWhite(3000));

    // The answer of a document that has just gone.
    QVERIFY(edge.mayGo(Again, false));
    edge.documentComes(true);
    QVERIFY(edge.mayGo(Again, false));
    edge.documentComes(false);
    edge.sent.clear();
    QTRY_VERIFY(edge.sent.join(u'\n').contains(u"commsHubDrawn"_s));
    QVERIFY(edge.mayGo(Again, false));
    edge.documentComes(true);
    edge.answer(S_OK, Yes);
    QCOMPARE(ground, shell);
#endif
}

/**
 * Edge ends the navigation as failed, with an empty page, and asks. On a PC that has much to do all of it arrives at once, and then the order
 * of things in the program is another one.
 */
void TestEdge::theQuestionComesWhateverEdgeSaysFirst_data()
{
#ifdef Q_OS_WIN
    QTest::addColumn<QString>("order"); // p: the empty page, e: the end, q: the question, a space: the program gets to do something
    QTest::newRow("question, end") << u"pqe"_s;
    QTest::newRow("question, its box, end") << u"pq e"_s;
    QTest::newRow("end, question") << u"peq"_s;
    QTest::newRow("end, and a while later the question") << u"pe q"_s;
    QTest::newRow("question before all others") << u"qpe"_s;
#endif
}

void TestEdge::theQuestionComesWhateverEdgeSaysFirst()
{
#ifdef Q_OS_WIN
    QFETCH(QString, order);
    Edge edge;
    Opened page(edge);
    QVERIFY2(page.isThere(), qPrintable(page.failures.join(u'\n')));
    QVERIFY(edge.mayGo(New, false));
    Asking* server = nullptr;
    for (const QChar step : std::as_const(order))
    {
        if (step == u'p') { edge.documentComes(true); }
        else if (step == u'e') { edge.navigationEnds(401); }
        else if (step == u'q') { server = &page.serverAsks(); }
        else { QTest::qWait(300); }
    }
    QTRY_VERIFY(page.box());
    QVERIFY(!server->isCancelled);
    QTest::qWait(100);
    QVERIFY(page.box());
    QVERIFY2(page.failures.isEmpty(), qPrintable(page.failures.join(u'\n')));
    QVERIFY(page.isLoading);

    // After a no Edge loads it again, and this time shows what the server has sent.
    page.box()->reject();
    QTRY_VERIFY(server->isRefused());
    QVERIFY(edge.mayGo(Again, false));
    edge.documentComes(false);
    edge.navigationEnds(401);
    QVERIFY(!page.isLoading);
    QCOMPARE(page.documents, 1);
    QVERIFY(page.view.widget()->isVisible());

    // Whoever wants to be asked after all reloads.
    page.view.reload(false);
    QTRY_VERIFY(edge.sent.join(u'\n').contains(u"Page.reload"_s));
    QVERIFY(edge.mayGo(Again, false));
    edge.documentComes(true);
    edge.navigationEnds(401);
    page.serverAsks();
    QTRY_VERIFY(page.box());
    QVERIFY(page.failures.isEmpty());
#endif
}

void TestEdge::anErrorWithoutAPageIsTold()
{
#ifdef Q_OS_WIN
    const QString alone = u"The site answered with error 401 and nothing else."_s;
    {
        Edge edge;
        Opened page(edge);
        QVERIFY2(page.isThere(), qPrintable(page.failures.join(u'\n')));
        QVERIFY(edge.mayGo(New, false));
        edge.documentComes(true);
        edge.navigationEnds(500);
        QCOMPARE(page.failures, QStringList { u"The site answered with error 500 and nothing else."_s });
        QVERIFY(!page.isLoading);
    }
    {
        // Nobody asks: the server has not said what it wants.
        Edge edge;
        Opened page(edge);
        QVERIFY2(page.isThere(), qPrintable(page.failures.join(u'\n')));
        QVERIFY(edge.mayGo(New, false));
        edge.documentComes(true);
        edge.navigationEnds(401);
        QVERIFY(page.failures.isEmpty());
        QTRY_COMPARE(page.failures, QStringList { alone });
        QVERIFY(!page.isLoading);
    }
    {
        // It asks, and has nothing to show to whoever does not answer.
        Edge edge;
        Opened page(edge);
        QVERIFY2(page.isThere(), qPrintable(page.failures.join(u'\n')));
        QVERIFY(edge.mayGo(New, false));
        edge.documentComes(true);
        edge.navigationEnds(401);
        const Asking& server = page.serverAsks();
        QTRY_VERIFY(page.box());
        page.box()->reject();
        QTRY_VERIFY(server.isRefused());
        QVERIFY(edge.mayGo(Again, false));
        edge.documentComes(true);
        edge.navigationEnds(401);
        QTRY_COMPARE(page.failures, QStringList { alone });
        QVERIFY(!page.isLoading);
        QTest::qWait(3500);
        QCOMPARE(page.failures.size(), 1);
    }
#endif
}

void TestEdge::wrongPasswordsEndWithThePageOfTheServer()
{
#ifdef Q_OS_WIN
    Edge edge;
    Opened page(edge);
    QVERIFY2(page.isThere(), qPrintable(page.failures.join(u'\n')));
    for (int attempt = 0; attempt < 3; ++attempt)
    {
        QVERIFY(edge.mayGo(attempt == 0 ? New : Again, false));
        edge.documentComes(true);
        const Asking& server = page.serverAsks();
        edge.navigationEnds(401);
        QTRY_VERIFY(page.box());
        page.answer(u"wrong"_s);
        QTRY_COMPARE(server.isCancelled, false);
        QCOMPARE(server.given, u"wrong:wrong"_s);
        QTRY_VERIFY(!page.box());
    }
    QVERIFY(edge.mayGo(Again, false));
    edge.documentComes(true);
    const Asking& oneTooMany = page.serverAsks();
    edge.navigationEnds(401);
    QTRY_VERIFY(oneTooMany.isRefused());
    QVERIFY(!page.box());
    QVERIFY(edge.mayGo(Again, false));
    edge.documentComes(false);
    edge.navigationEnds(401);
    QCOMPARE(page.documents, 1);
    QVERIFY(!page.isLoading);
    QVERIFY(page.failures.isEmpty());
#endif
}

void TestEdge::aReloadKeepsTheQuestion()
{
#ifdef Q_OS_WIN
    Edge edge;
    Opened page(edge);
    QVERIFY2(page.isThere(), qPrintable(page.failures.join(u'\n')));
    QVERIFY(edge.mayGo(New, false));
    edge.documentComes(true);
    edge.navigationEnds(401);
    const Asking& first = page.serverAsks();
    QTRY_VERIFY(page.box());
    QTest::qWait(3500); // However long somebody thinks about it.
    QVERIFY(page.box());
    QVERIFY(page.isLoading);
    page.view.reload(false);
    QCOMPARE(edge.page.calls(&ICoreWebView2::Navigate), 2); // Not a reload, which would be one of the empty page.
    QVERIFY(edge.mayGo(New, false));
    edge.documentComes(true);
    edge.navigationEnds(401);
    const Asking& second = page.serverAsks();
    QTest::qWait(100);
    QCOMPARE(page.view.widget()->findChildren<SignInDialog*>().size(), 1);
    page.answer(u"ann"_s);
    QTRY_COMPARE(second.given, u"ann:ann"_s);
    QCOMPARE(second.isCancelled, false);
    QCOMPARE(first.given, second.given);
    QVERIFY(edge.mayGo(Again, false));
    edge.documentComes(false);
    edge.navigationEnds(200);
    QVERIFY(!page.isLoading);
    QVERIFY(page.failures.isEmpty());
#endif
}

void TestEdge::theQuestionGoesWithItsPage()
{
#ifdef Q_OS_WIN
    Edge edge;
    Opened page(edge);
    QVERIFY2(page.isThere(), qPrintable(page.failures.join(u'\n')));
    QVERIFY(edge.mayGo(New, false));
    edge.documentComes(true);
    const Asking& first = page.serverAsks();
    edge.navigationEnds(401);
    QTRY_VERIFY(page.box());
    page.window.showMinimized(); // To look the password up.
    QTest::qWait(50);
    page.window.showNormal();
    QTest::qWait(50);
    QVERIFY(page.box() && page.box()->isVisible());
    QVERIFY(!first.isCancelled);

    // Another app comes to the front. Until its page has drawn, this one is still seen, but disabled.
    page.view.widget()->show();
    page.view.widget()->setEnabled(false);
    QTRY_VERIFY(!page.box());
    QVERIFY(first.isRefused());
    QVERIFY(page.view.widget()->isVisible());
    page.view.widget()->setParent(nullptr);
    page.view.widget()->setEnabled(true);

    // It does so between Edge's question and the box.
    page.view.widget()->setParent(&page.window);
    QVERIFY(edge.mayGo(Again, false));
    edge.documentComes(true);
    const Asking& second = page.serverAsks();
    QVERIFY(!second.isCancelled);
    page.view.widget()->setParent(nullptr);
    edge.navigationEnds(401);
    QTRY_VERIFY(second.isRefused());
    QVERIFY(!page.box());

    // Now the app itself goes, to a page that asks for nothing.
    page.view.widget()->setParent(&page.window);
    QVERIFY(edge.mayGo(Again, false));
    edge.documentComes(true);
    edge.navigationEnds(401);
    const Asking& third = page.serverAsks();
    QTRY_VERIFY(page.box());
    QVERIFY(edge.mayGo(New, false));
    edge.documentComes(false);
    QVERIFY(third.isRefused());
    QTRY_VERIFY(!page.box());
    edge.navigationEnds(200);
    QVERIFY(!page.isLoading);
    QVERIFY(page.failures.isEmpty());
#endif
}

/**
 * The stage hides the dock while a film fills the screen, and says so on its windows. Whoever opens the whole window instead takes the page there,
 * and Windows ends the box with the dock.
 */
void TestEdge::theQuestionComesBackWithTheDock()
{
#ifdef Q_OS_WIN
    Edge edge;
    Opened page(edge);
    QVERIFY2(page.isThere(), qPrintable(page.failures.join(u'\n')));
    QVERIFY(edge.mayGo(New, false));
    edge.documentComes(true);
    edge.navigationEnds(401);
    const Asking& server = page.serverAsks();
    QTRY_VERIFY(page.box());
    page.window.setProperty(DockStage::MakesWay, true);
    page.window.hide();
    QTest::qWait(50);
    page.window.setProperty(DockStage::MakesWay, false);
    page.window.show();
    QTest::qWait(50);
    QVERIFY(page.box() && page.box()->isVisible());
    QVERIFY(!server.isCancelled);

    // The dock is folded before the film is over.
    page.window.setProperty(DockStage::MakesWay, true);
    page.window.hide();
    QTest::qWait(50);
    QVERIFY(page.box());
    page.window.setProperty(DockStage::MakesWay, false);
    QTRY_VERIFY(!page.box());
    QVERIFY(server.isRefused());

    page.window.show();
    const Asking& second = page.serverAsks();
    QTRY_VERIFY(page.box());
    page.window.setProperty(DockStage::MakesWay, true);
    page.window.hide();
    QWidget whole;
    page.view.widget()->setParent(&whole);
    whole.show();
    page.view.widget()->show();
    QTRY_VERIFY(!page.box());
    QVERIFY(second.isRefused());
    page.view.widget()->setParent(nullptr);
#endif
}

/** The film ends for it, and the page has never left its window. Edge says so once more when the box is open already. */
void TestEdge::theBoxOfAPageGoesWithItsWindowAndNotWithAFilm()
{
#ifdef Q_OS_WIN
    Edge edge;
    QWidget whole; // Goes last. When the second of two windows that have shown a page goes first, Qt crashes without a screen ("offscreen", 6.11.2).
    Opened page(edge);
    QVERIFY2(page.isThere(), qPrintable(page.failures.join(u'\n')));
    QVERIFY(edge.mayGo(New, false));
    edge.documentComes(false);
    edge.navigationEnds(200);
    QList<bool> films;
    connect(&page.view, &WebView::fullScreenChanged, this, [&films](bool on) { films.append(on); });
    const auto box = [&page] { return page.view.widget()->findChild<Box*>(); };
    const auto answered = [&edge] { return edge.boxWaits.calls(&ICoreWebView2Deferral::Complete); };

    page.window.activateWindow();
    const bool mayFilm = isUserHere();                      // Not without a screen: no window of ours is in front then.
    edge.filmPlays(true);
    QCOMPARE(films, mayFilm ? QList<bool> { true } : QList<bool>());
    edge.pageWaits();
    QTRY_VERIFY(box());
    QCOMPARE(films, mayFilm ? (QList<bool> { true, false }) : QList<bool>());
    edge.filmPlays(false);
    QTest::qWait(50);
    QVERIFY(box() && box()->isVisible());
    QCOMPARE(answered(), 0);

    page.view.widget()->setParent(&whole);
    page.view.widget()->show();
    whole.show();
    QTRY_VERIFY(!box());
    QCOMPARE(answered(), 1);
    QCOMPARE(edge.box.calls(&ICoreWebView2ScriptDialogOpeningEventArgs::Accept), 0);

    edge.pageWaits();
    QTRY_VERIFY(box());
    QCOMPARE(box()->parentWidget()->window(), &whole);
    box()->accept();
    QCOMPARE(answered(), 2);
    QCOMPARE(edge.box.calls(&ICoreWebView2ScriptDialogOpeningEventArgs::Accept), 1);
#endif
}

/** As with the window that it belongs to. Then it does not say that it has finished, and nothing else would end the loading. */
void TestEdge::aBoxThatIsDestroyedIsANo()
{
#ifdef Q_OS_WIN
    Edge edge;
    Opened page(edge);
    QVERIFY2(page.isThere(), qPrintable(page.failures.join(u'\n')));
    QVERIFY(edge.mayGo(New, false));
    edge.documentComes(true);
    edge.navigationEnds(401);
    const Asking& server = page.serverAsks();
    QTRY_VERIFY(page.box());
    QTest::qWait(3500);                                     // Longer than the program waits for a question.
    delete page.box();
    QVERIFY(server.isRefused());
    QTRY_COMPARE(page.failures.size(), 1);
    QVERIFY(!page.isLoading);
#endif
}

void TestEdge::aPageIsMutedBeforeItGoesAnywhere()
{
#ifdef Q_OS_WIN
    for (const bool isMuted : { false, true })
    {
        QTemporaryDir folder;
        Edge edge;
        QList<BOOL> said;
        QList<BOOL> atFirst { -1 };
        edge.page.on(&ICoreWebView2_8::put_IsMuted, [&](BOOL muted) { said.append(muted); return S_OK; });
        edge.page.on(&ICoreWebView2::Navigate, [&](LPCWSTR) { atFirst = said; return S_OK; });
        Delegate delegate;
        const auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path());
        View view(runtime, QString::fromWCharArray(Profile), Service {}, delegate);
        if (isMuted) { view.setMuted(true); }
        view.load(QUrl(QString::fromWCharArray(Address)));
        QTRY_COMPARE(edge.page.calls(&ICoreWebView2::Navigate), 1);
        QCOMPARE(atFirst, isMuted ? QList<BOOL> { TRUE } : QList<BOOL>());
        view.setMuted(!isMuted);
        view.setMuted(!isMuted);
        QCOMPARE(said, isMuted ? (QList<BOOL> { TRUE, FALSE }) : QList<BOOL> { TRUE });
    }
#endif
}

/** A backup or a virus scanner has them. Then Edge comes with none, and its page would look signed out. So there is no page, and no answer. */
void TestEdge::aCheckTakesNoHeldCookiesForASignOut()
{
#ifdef Q_OS_WIN
    QTemporaryDir folder;
    const QString profile = QString::fromWCharArray(Profile);
    const QString inside = folder.path() + u"/EBWebView/"_s + profile + u"/Network/"_s;
    QVERIFY(QDir().mkpath(inside));
    QFile known(folder.path() + u"/profiles-opened.txt"_s); // Those in which our cookie was the last time.
    QVERIFY(known.open(QIODevice::WriteOnly) && known.write(profile.toUtf8()) > 0);
    known.close();
    HANDLE held = CreateFileW(QDir::toNativeSeparators(inside + u"Cookies"_s).toStdWString().c_str(), GENERIC_READ, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    QVERIFY(held != INVALID_HANDLE_VALUE);
    const auto letGo = [&held] { if (held != INVALID_HANDLE_VALUE) { CloseHandle(std::exchange(held, INVALID_HANDLE_VALUE)); } };
    const auto atLast = qScopeGuard(letGo);

    Edge edge;
    Fake cookies { S_OK };
    Fake list;
    Fake ours;
    edge.page.gives(&ICoreWebView2_2::get_CookieManager, cookies);
    cookies.on(&ICoreWebView2CookieManager::GetCookies, [&list](LPCWSTR, ICoreWebView2GetCookiesCompletedHandler* waits)
    {
        return waits->Invoke(S_OK, list.as<ICoreWebView2CookieList>());
    });
    list.on(&ICoreWebView2CookieList::get_Count, [&held](UINT* count) { *count = held == INVALID_HANDLE_VALUE ? 1 : 0; return S_OK; });
    list.on(&ICoreWebView2CookieList::GetValueAtIndex, [&ours](UINT, ICoreWebView2Cookie** cookie)
    {
        *cookie = ours.as<ICoreWebView2Cookie>();
        (*cookie)->AddRef();
        return S_OK;
    });
    ours.gives(&ICoreWebView2Cookie::get_Domain, L"opened.comms-hub.invalid");
    edge.page.on(&ICoreWebView2::Navigate, [](LPCWSTR) { return S_OK; });

    Delegate delegate;
    const auto runtime = std::make_shared<Runtime>(Edge::loader(), folder.path());
    QElapsedTimer clock;
    clock.start();
    ServiceManager manager([&](const Service& service) { return std::make_unique<View>(runtime, profile, service, delegate); },
                           [&clock] { return clock.elapsed(); });
    HubConfig config;
    Service mail;
    mail.id = u"mail"_s;
    mail.url = QUrl(u"https://mail.google.com/"_s);
    mail.shortChecks = true;
    config.services = { mail };
    manager.sync(config);
    QStringList broke;
    connect(&manager, &ServiceManager::lookBroke, this, [&broke](const QString& id) { broke.append(id); });
    QVERIFY(manager.look(mail.id));
    QTRY_COMPARE_WITH_TIMEOUT(broke, QStringList { mail.id }, 40'000); // Edge's file is waited for first.
    QVERIFY(!manager.isLooking(mail.id));
    QVERIFY(!manager.state(mail.id).signedOut);
    QCOMPARE(edge.page.calls(&ICoreWebView2::Navigate), 0);

    letGo();
    QVERIFY(QTest::qWaitFor([&] { return manager.look(mail.id); })); // When the last page has gone.
    QTRY_COMPARE_WITH_TIMEOUT(edge.page.calls(&ICoreWebView2::Navigate), 1, 20'000);
    QCOMPARE(broke.size(), 1);
#endif
}

QTEST_MAIN(TestEdge)
#include "tst_engine_edge.moc"
