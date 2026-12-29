/**
 * @file StubEngine.cpp
 * @brief COMMSHUB_ENGINE=none: views that show a label instead of a page, to run and test the shell without a browser.
 */
#include "engine/Engine.h"

#include <QLabel>
#include <QTimer>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** Keeps a history and reports every load as finished, one event loop turn later, in the order a real page would. */
class StubView final : public WebView
{
public:
    explicit StubView(const Service& service) : m_name(service.name)
    {
        m_label->setAlignment(Qt::AlignCenter);
        m_label->setTextFormat(Qt::PlainText);
        m_label->setWordWrap(true);
        m_label->setFocusPolicy(Qt::StrongFocus);
        show();
    }

    QWidget* widget() override { return m_label.get(); }

    void load(const QUrl& url) override
    {
        const QString scheme = url.scheme();
        if (!url.isValid() || url.host().isEmpty() || (scheme != "https"_L1 && scheme != "http"_L1)) { return; }
        m_history.resize(m_current + 1);
        // A long session in the shell must not grow without end either.
        if (m_history.size() == MaxHistory) { m_history.removeFirst(); }
        m_history.append(url);
        go(m_history.size() - 1);
    }

    void reload(bool) override { if (m_current >= 0) { go(m_current); } }
    void reloadWithForm(bool bypassCache) override { reload(bypassCache); }
    void back() override { if (canGoBack()) { go(m_current - 1); } }
    void forward() override { if (canGoForward()) { go(m_current + 1); } }
    bool canGoBack() const override { return m_current > 0; }
    bool canGoForward() const override { return m_current + 1 < m_history.size(); }
    QUrl url() const override { return m_current < 0 ? QUrl() : m_history.at(m_current); }
    QString title() const override { return m_current < 0 ? QString() : url().host(); }
    bool isAudible() const override { return false; }

    void setZoom(double factor) override
    {
        QFont font;
        font.setPointSizeF(font.pointSizeF() * std::clamp(factor, 0.5, 2.0));
        m_label->setFont(font);
    }
    void find(const QString&, bool) override { later([this] { emit findResult(0, 0); }); }
    void openDevTools() override {}
    void focusPage() override { m_label->setFocus(Qt::OtherFocusReason); }
    void setPace(Pace) override {}

    void queryGuestState(bool, int, std::function<void(GuestState)> callback) override
    {
        GuestState nothingToProtect;
        nothingToProtect.answered = true;
        later([callback = std::move(callback), nothingToProtect] { callback(nothingToProtect); });
    }
    QList<qint64> processIds() const override { return {}; }

private:
    static constexpr qsizetype MaxHistory = 50;

    template <typename Work>
    void later(Work work) { QTimer::singleShot(0, this, std::move(work)); }

    void show()
    {
        const QString address = url().toDisplayString();
        m_label->setText(address.isEmpty() ? m_name : u"%1\n%2\n\nThis build has no web engine."_s.arg(m_name, address));
    }

    void go(qsizetype index)
    {
        m_current = index;
        show();
        // Last, because any of these signals may make the shell destroy this view.
        later([this]
        {
            const QPointer<StubView> self(this);
            emit urlChanged(url());
            if (self) { emit navigationCommitted(url()); }
            if (self) { emit titleChanged(title()); }
            if (self) { emit historyChanged(); }
            if (self) { emit loadingChanged(false); }
        });
        emit loadingChanged(true);
    }

    QString m_name;
    std::unique_ptr<QLabel> m_label = std::make_unique<QLabel>();
    QList<QUrl> m_history;
    qsizetype m_current = -1;
};

class StubEngine final : public Engine
{
public:
    QString description() const override { return u"No web engine"_s; }
    std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate&) override { return std::make_unique<StubView>(service); }
    void releaseProfile(const QString&) override {}
    void deleteProfileData(const QString&, std::function<void(bool)> done) override
    {
        // There never was any data.
        if (done) { QTimer::singleShot(0, this, [done = std::move(done)] { done(true); }); }
    }
    QList<qint64> sharedProcessIds() const override { return {}; }
};

} // namespace

void Engine::prepareProcess(int&, char**)
{
}

QString Engine::installed()
{
    return {};
}

std::unique_ptr<Engine> Engine::create(const EngineOptions&, QString*)
{
    return std::make_unique<StubEngine>();
}

} // namespace hub
