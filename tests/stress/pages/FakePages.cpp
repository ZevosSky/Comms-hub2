/**
 * @file FakePages.cpp
 * @brief An engine without a browser. Its pages are widgets with a field and some buttons, load for a moment, fail while the
 *        network is down, and ask for the same things as real ones, through the same calls.
 */
#include "pages/Pages.h"

#include "engine/WebView.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

namespace
{

class FakeSite;

/** What the pages of a run share. Outlives them. */
struct Site
{
    bool network = true;
    int made = 0;
    QList<FakeSite*> alive;                                 ///< In the order in which they were made.
    QHash<QString, int> asked;
};

/** What one sees of a page. It is taken out and put into a window of its own for full screen. */
class PageContent : public QWidget
{
public:
    std::function<bool(const QKeyEvent&)> pressed;
    std::function<void(const QString&)> does;
    QString app;
    QString line;
    QLineEdit* field;

    PageContent() : field(new QLineEdit(this))
    {
        setFocusPolicy(Qt::StrongFocus);
        field->setObjectName(u"field"_s);
        installEventFilter(this);
        field->installEventFilter(this);
        auto* layout = new QVBoxLayout(this);
        layout->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        layout->addSpacing(60);
        layout->addWidget(field);
        for (const QString& command : { u"camera"_s, u"screen"_s, u"notify"_s, u"pop-out"_s, u"full screen"_s, u"download"_s, u"mail"_s, u"elsewhere"_s, u"close"_s })
        {
            auto* button = new QPushButton(command, this);
            button->setFocusPolicy(Qt::ClickFocus);
            button->installEventFilter(this);
            QObject::connect(button, &QPushButton::clicked, this, [this, command] { if (does) { does(command); } });
            layout->addWidget(button, 0, Qt::AlignLeft);
        }
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(0xf4, 0xf4, 0xf0));
        painter.setPen(Qt::black);
        painter.drawText(QRect(12, 8, width() - 24, 48), Qt::AlignLeft | Qt::TextWordWrap, app + u"\n"_s + line);
    }

    /** The keyboard goes round in a page and never leaves it by itself. */
    bool focusNextPrevChild(bool) override { return true; }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::KeyPress && pressed && pressed(*static_cast<QKeyEvent*>(event))) { return true; }
        return QWidget::eventFilter(watched, event);
    }
};

/** The place of a page in the program's window. */
class PagePlace : public QWidget
{
public:
    explicit PagePlace(PageContent* content) : m_content(content)
    {
        setFocusPolicy(Qt::StrongFocus);
        setFocusProxy(content);
        content->setParent(this);
    }
    void take()
    {
        m_content->setParent(this);
        m_content->setGeometry(rect());
        m_content->show();
    }

protected:
    void resizeEvent(QResizeEvent*) override { if (m_content->parentWidget() == this) { m_content->setGeometry(rect()); } }

private:
    PageContent* m_content;
};

class FullScreen : public QWidget
{
public:
    std::function<void()> leaves;
    FullScreen() { setWindowTitle(u"A page in full screen"_s); }

protected:
    void closeEvent(QCloseEvent* event) override
    {
        event->ignore();
        if (leaves) { QMetaObject::invokeMethod(this, leaves, Qt::QueuedConnection); }
    }
};

class FakeSite : public WebView
{
public:
    FakeSite(Site& site, Service service, WebViewDelegate& delegate)
        : m_site(site), m_service(std::move(service)), m_delegate(delegate), m_content(new PageContent), m_place(new PagePlace(m_content))
    {
        m_serial = ++m_site.made;
        m_site.alive.append(this);
        m_content->app = m_service.id;
        m_content->pressed = [this](const QKeyEvent& key)
        {
            if (m_full && key.key() == Qt::Key_Escape) { leaveFullScreen(); return true; }
            return during([&] { return m_delegate.keyPressed(*this, key.key(), key.modifiers(), key.isAutoRepeat()); });
        };
        m_content->does = [this](const QString& command) { act(command, 1, true); };
        m_load.setSingleShot(true);
        connect(&m_load, &QTimer::timeout, this, [this] { arrive(); });
    }

    ~FakeSite() override
    {
        m_site.alive.removeOne(this);
        leaveQuietly();
        delete m_place;
    }

    const QString& app() const { return m_service.id; }

    /** See Pages::tell(). `clicked`: by the user, on the page. */
    void act(const QString& command, int value, bool clicked)
    {
        if (command == "title"_L1) { setTitle(value > 0 ? u"(%1) %2"_s.arg(value).arg(m_service.id) : m_service.id + QString(u' ').repeated(-value) + u"<b>&amp;"_s); }
        else if (command == "alert"_L1) { alertUser(value); }
        else if (command == "camera"_L1) { ask(value % 2 ? Permission::Camera : Permission::CameraAndMicrophone); }
        else if (command == "screen"_L1) { ask(Permission::ScreenCapture); }
        else if (command == "notify"_L1) { ask(Permission::Notifications); }
        else if (command == "pop-out"_L1) { if (clicked) { popOut(value); } else { m_waiting.append(command); } }
        else if (command == "full screen"_L1) { if (clicked) { enterFullScreen(); } else { m_waiting.append(command); } }
        else if (command == "download"_L1) { download(value); }
        else if (command == "mail"_L1) { during([&] { m_delegate.externalLink(*this, QUrl(u"mailto:somebody@example.com"_s), clicked); return true; }); }
        else if (command == "elsewhere"_L1) { goTo(QUrl(u"https://elsewhere.example.net/"_s)); }
        else if (command == "sign in"_L1) { goTo(QUrl(u"https://accounts.google.com/signin"_s)); }
        else if (command == "hang"_L1) { m_hangsUntil = QDateTime::currentMSecsSinceEpoch() + value; }
        else if (command == "crash"_L1) { during([&] { emit rendererGone(u"crashed"_s); return true; }); }
        else if (command == "close"_L1) { during([&] { m_delegate.closeRequested(*this); return true; }); }
        else if (command == "draft"_L1) { m_content->field->setText(value > 0 ? u"An unsent message"_s : QString()); }
        else if (command == "veto"_L1) { m_vetoes = true; }
        // A click lets happen what had waited for one.
        if (clicked && !m_waiting.isEmpty()) { act(m_waiting.takeFirst(), value, true); }
    }

    // ---- WebView

    QWidget* widget() override { return m_place; }
    void load(const QUrl& url) override
    {
        count("load");
        goTo(url);
    }
    void reload(bool bypassCache) override
    {
        count(bypassCache ? "hard reload" : "reload");
        goTo(m_url);
    }
    void reloadWithForm(bool bypassCache) override { reload(bypassCache); } // It has no forms, so formHeld() is never said.
    void back() override
    {
        count("back");
        if (m_at > 0) { --m_at; goTo(m_history.at(m_at), false); }
    }
    void forward() override
    {
        count("forward");
        if (m_at + 1 < m_history.size()) { ++m_at; goTo(m_history.at(m_at), false); }
    }
    bool canGoBack() const override { return m_at > 0; }
    bool canGoForward() const override { return m_at + 1 < m_history.size(); }
    QUrl url() const override { return m_url; }
    QString title() const override { return m_title; }
    bool isAudible() const override { return false; }
    void setZoom(double factor) override
    {
        m_content->line = u"%1 at %2 %"_s.arg(m_url.toString()).arg(std::lround(factor * 100));
        m_content->update();
    }
    void find(const QString& text, bool) override
    {
        if (!text.isEmpty()) { emit findResult(1, int(text.size())); }
    }
    void openDevTools() override {}
    void focusPage() override { m_place->setFocus(Qt::OtherFocusReason); }
    void leaveFullScreen() override
    {
        if (!m_full) { return; }
        leaveQuietly();
        emit fullScreenChanged(false);
    }
    void setPace(Pace) override {}

    void queryGuestState(bool askUnload, int timeoutMs, std::function<void(GuestState)> callback) override
    {
        const auto answer = [this, askUnload, callback = std::move(callback)](bool answers)
        {
            GuestState guest;
            guest.answered = answers;
            guest.draft = answers && !m_content->field->text().isEmpty();
            guest.vetoesUnload = answers && askUnload && m_vetoes;
            during([&] { callback(guest); return true; });
        };
        if (hangs()) { QTimer::singleShot(timeoutMs, this, [answer] { answer(false); }); }
        else { QTimer::singleShot(2, this, [answer] { answer(true); }); }
    }

    QList<qint64> processIds() const override { return { QCoreApplication::applicationPid() }; }
    bool isInCall() const override { return m_inCall > 0; }

private:
    bool hangs() const { return QDateTime::currentMSecsSinceEpoch() < m_hangsUntil; }
    void count(const char* what) { ++m_site.asked[QString::fromLatin1(what) + u' ' + m_service.id]; }

    /** Runs a call to the program, which may well end this page meanwhile. */
    template <typename Work> bool during(Work work)
    {
        const QPointer<FakeSite> self(this);
        ++m_inCall;
        const bool result = work();
        if (self) { --m_inCall; }
        return result;
    }

    void goTo(const QUrl& url, bool isNew = true)
    {
        if (!url.isValid()) { return; }
        if (isNew && (m_at < 0 || m_history.at(m_at) != url))
        {
            m_history.resize(m_at + 1);
            m_history.append(url);
            ++m_at;
        }
        m_wanted = url;
        emit loadingChanged(true);
        m_load.start(20 + (m_serial * 37 + int(m_history.size()) * 53) % 180); // Different, but the same in the next run.
    }

    void arrive()
    {
        if (hangs()) { m_load.start(100); return; }
        m_url = m_wanted;
        emit urlChanged(m_url);
        if (!m_site.network)
        {
            emit loadingChanged(false);
            emit loadFailed(LoadFailure::Network, u"net::ERR_INTERNET_DISCONNECTED"_s);
            return;
        }
        m_content->field->clear();
        m_vetoes = false;
        m_content->line = m_url.toString();
        m_content->update();
        const QPointer<FakeSite> self(this);
        emit navigationCommitted(m_url);
        if (self) { emit loadingChanged(false); }
        if (self) { emit historyChanged(); }
        if (self) { setTitle(m_service.id); }
    }

    void setTitle(const QString& title)
    {
        m_title = title;
        during([&] { emit titleChanged(title); return true; });
    }

    void alertUser(int number)
    {
        during([&]
        {
            m_delegate.notification(*this, { .title = u"%1 <b>says</b>"_s.arg(m_service.id), .body = u"Message %1"_s.arg(number), .tag = {}, .origin = m_url, .click = {}, .close = {} });
            return true;
        });
    }

    void ask(Permission permission)
    {
        during([&] { m_delegate.permission(*this, m_url.isEmpty() ? m_service.url : m_url, permission, [](bool) {}); return true; });
    }

    void popOut(int value)
    {
        auto request = std::make_shared<NewWindowRequest>();
        request->url = m_service.url;
        request->userInitiated = true;
        request->requestedGeometry = QRect(40 * (value % 20), 30 * (value % 20), 420, 320);
        request->accept = [url = m_service.url](WebView* popup) { if (popup) { popup->load(url); } };
        during([&] { m_delegate.newWindow(*this, request); return true; });
    }

    void download(int value)
    {
        QString path;
        const QPointer<FakeSite> self(this);
        during([&] { path = m_delegate.downloadPath(*this, u"file %1.txt"_s.arg(value)); return true; });
        if (!self || path.isEmpty()) { return; }
        QTimer::singleShot(100 + value % 3000, this, [this, path, value]
        {
            QFile file(path);
            const bool ok = value % 5 != 0 && file.open(QIODevice::WriteOnly);
            if (ok) { file.write("a file of the stress test\n"); }
            file.close();
            m_delegate.downloadFinished(*this, path, ok, ok ? DownloadProblem::Unknown : DownloadProblem::ConnectionLost);
        });
    }

    void enterFullScreen()
    {
        if (m_full || !m_place->isVisible()) { return; }
        m_full = std::make_unique<FullScreen>();
        m_full->leaves = [this] { leaveFullScreen(); };
        m_content->setParent(m_full.get());
        auto* layout = new QVBoxLayout(m_full.get());
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(m_content);
        m_full->showFullScreen();
        m_content->show();
        m_full->activateWindow();
        m_content->setFocus();
        emit fullScreenChanged(true);
    }

    void leaveQuietly()
    {
        if (!m_full) { return; }
        m_place->take();
        m_full->hide();
        m_full->leaves = nullptr;
        m_full.release()->deleteLater();                    // Its own key press may have asked for this.
    }

    Site& m_site;
    const Service m_service;
    WebViewDelegate& m_delegate;
    PageContent* m_content;                                 ///< A child of m_place, or of m_full meanwhile.
    PagePlace* m_place;                                     ///< Ours, though the program borrows it.
    std::unique_ptr<FullScreen> m_full;
    QTimer m_load;
    QUrl m_url;
    QUrl m_wanted;
    QList<QUrl> m_history;
    qsizetype m_at = -1;
    QString m_title;
    QStringList m_waiting;                                  ///< For a click.
    qint64 m_hangsUntil = 0;
    int m_serial = 0;
    int m_inCall = 0;
    bool m_vetoes = false;                                  ///< Does not want to be left.
};

class FakeEngine : public Engine
{
public:
    explicit FakeEngine(Site& site) : m_site(site) {}
    QString description() const override { return u"Pages without a browser"_s; }
    std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate& delegate) override { return std::make_unique<FakeSite>(m_site, service, delegate); }
    void releaseProfile(const QString&) override {}
    void deleteProfileData(const QString&, std::function<void(bool)> done) override
    {
        QTimer::singleShot(120, this, [done = std::move(done)] { done(true); });
    }
    QList<qint64> sharedProcessIds() const override { return {}; }

private:
    Site& m_site;
};

class FakePages final : public Pages
{
public:
    std::unique_ptr<Engine> makeEngine(const EngineOptions&, QString*) override { return std::make_unique<FakeEngine>(m_site); }
    QUrl address(const QString& app) const override { return QUrl(u"https://%1.example.com/"_s.arg(app)); }

    void tell(const QString& app, const QString& command, int value) override
    {
        const auto found = std::ranges::find(m_site.alive, app, &FakeSite::app);
        if (found != m_site.alive.end()) { (*found)->act(command, value, false); }
    }

    void setNetwork(bool up) override { m_site.network = up; }
    QString appOf(WebView& view) const override
    {
        const auto found = std::ranges::find(m_site.alive, &view);
        return found == m_site.alive.end() ? QString() : (*found)->app();
    }
    QHash<QString, int> asked() const override { return m_site.asked; }
    int alive() const override { return int(m_site.alive.size()); }

private:
    Site m_site;
};

} // namespace

std::unique_ptr<Pages> makeFakePages()
{
    return std::make_unique<FakePages>();
}

} // namespace stress
