/**
 * @file FakeWebView.h
 * @brief A page without an engine: records what it is told, answers as scripted, and counts how many exist.
 */
#pragma once

#include "engine/WebView.h"

#include <QList>
#include <QPointer>
#include <QStringList>

#include <functional>
#include <utility>

namespace hub::test
{

class FakeWebView;

/** What outlives the views of one test. Declare it before whatever owns the views. */
struct FakeWebViews
{
    using Callback = std::function<void(GuestState)>;

    int live = 0;
    int created = 0;
    int destroyedWhileBusy = 0;           ///< Views deleted while one of their own signals or calls was running.
    QList<QPointer<FakeWebView>> all;     ///< In order of creation; null once destroyed.
    QList<Callback> unanswered;           ///< Questions nobody answered yet, kept so tests can answer far too late.

    FakeWebView* at(qsizetype index) const { return all.at(index).data(); }
    FakeWebView* last() const { return all.last().data(); }
};

class FakeWebView : public WebView
{
public:
    enum class Reply { AtOnce, Later };

    FakeWebView(FakeWebViews& views, Service config) : service(std::move(config)), m_views(views)
    {
        ++m_views.live;
        ++m_views.created;
        m_views.all.append(this);
    }

    ~FakeWebView() override
    {
        if (onDestroy) { onDestroy(); }
        --m_views.live;
        if (m_busy > 0) { ++m_views.destroyedWhileBusy; }
    }

    // ---- Script -----------------------------------------------------------------------------------------------

    const Service service;
    Reply reply = Reply::AtOnce;
    GuestState guest { true, false, 0, false };
    bool audible = false;
    bool backAvailable = false;
    bool forwardAvailable = false;
    bool cameFromForm = false;
    std::function<void()> onLoad;         ///< Runs inside load(), like an engine that fails at once.
    std::function<void()> onQuestion;     ///< Runs inside queryGuestState(), before the answer.
    std::function<void()> onDestroy;      ///< Runs first in the destructor.

    // ---- Record -----------------------------------------------------------------------------------------------

    QList<QUrl> loads;
    int reloads = 0;
    int hardReloads = 0;
    QList<bool> formsSent;                ///< Again: one for each time, true past the cache.
    int questions = 0;
    int forgotten = 0;
    int findKeys = 0;
    QList<double> zooms;
    QList<Pace> paces;
    QList<bool> mutes;

    // ---- What an engine would report. The view must survive every one of these. -------------------------------

    void reportUrl(const QUrl& address) { during([&] { m_url = address; emit urlChanged(address); }); }
    void reportNavigating(const QUrl& address) { during([&] { emit navigating(address); }); }
    void reportCommit(const QUrl& address)
    {
        during([&] { m_url = address; emit urlChanged(address); emit navigationCommitted(address); emit loadingChanged(false); });
    }
    void reportLoading(bool loading) { during([&] { emit loadingChanged(loading); }); }
    void reportFailure(LoadFailure kind, const QString& message) { during([&] { emit loadFailed(kind, message); }); }
    void reportRefusal() { during([&] { emit refused(); }); }
    void reportCrash(const QString& reason) { during([&] { emit rendererGone(reason); }); }
    void reportAudible(bool now) { during([&] { audible = now; emit audibleChanged(now); }); }
    void reportHistory(bool canBack, bool canForward)
    {
        during([&] { backAvailable = canBack; forwardAvailable = canForward; emit historyChanged(); });
    }
    void reportTitle(const QString& text) { during([&] { emit titleChanged(text); }); }

    /** Runs `action` as if the engine were in the middle of a callback of this page. */
    template <typename Action>
    void during(Action action)
    {
        ++m_busy;
        action();
        --m_busy;
    }

    // ---- WebView ----------------------------------------------------------------------------------------------

    QWidget* widget() override { return nullptr; }
    void load(const QUrl& address) override
    {
        during([&]
        {
            loads.append(address);
            m_url = address;
            if (onLoad) { onLoad(); }
        });
    }
    void reload(bool bypassCache) override
    {
        if (!cameFromForm) { ++(bypassCache ? hardReloads : reloads); return; }
        QMetaObject::invokeMethod(this, [this, bypassCache] { during([&] { emit formHeld(bypassCache); }); }, Qt::QueuedConnection);
    }
    void reloadWithForm(bool bypassCache) override { formsSent.append(bypassCache); }
    void back() override {}
    void forward() override {}
    bool canGoBack() const override { return backAvailable; }
    bool canGoForward() const override { return forwardAvailable; }
    QUrl url() const override { return m_url; }
    QString title() const override { return {}; }
    bool isAudible() const override { return audible; }
    void setZoom(double factor) override { zooms.append(factor); }
    void find(const QString&, bool) override {}
    void pressFind() override { ++findKeys; }
    void openDevTools() override {}
    void focusPage() override {}
    void forgetPermissions() override { ++forgotten; }
    void setPace(Pace pace) override { paces.append(pace); }
    void setMuted(bool muted) override { mutes.append(muted); }
    void queryGuestState(bool askUnload, int, std::function<void(GuestState)> callback) override
    {
        during([&]
        {
            ++questions;
            if (onQuestion) { onQuestion(); }
            if (reply == Reply::Later)
            {
                m_views.unanswered.append(std::move(callback));
                return;
            }
            GuestState answer = guest;
            answer.vetoesUnload = askUnload && guest.vetoesUnload;
            callback(answer);
        });
    }
    QList<qint64> processIds() const override { return {}; }
    bool isInCall() const override { return m_busy > 0; }

private:
    FakeWebViews& m_views;
    QUrl m_url;
    int m_busy = 0;
};

} // namespace hub::test
