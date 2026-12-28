/**
 * @file WebView2Engine.h
 * @brief Engine on Microsoft Edge WebView2: one environment, one named profile per app.
 */
#pragma once

#include "engine/Engine.h"
#include "engine/webview2/WebView2ProfileEraser.h"
#include "engine/webview2/WebView2Runtime.h"

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace hub::webview2
{

/** The profile that belongs to a service id. Different ids never share one, also not when only their case differs. */
QString profileNameFor(const QString& serviceId);

class WebView2Engine final : public Engine
{
    Q_OBJECT

public:
    WebView2Engine(std::shared_ptr<Runtime> runtime, const QString& profileRoot);

    QString description() const override;
    std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate& delegate) override;
    void releaseProfile(const QString& serviceId) override;
    void deleteProfileData(const QString& serviceId, std::function<void(bool)> done) override;
    void forgetSession(const QString& serviceId) override;
    void writeSignIns(std::function<void()> done) override { m_runtime->profiles().writeAll(std::move(done)); }
    QList<qint64> sharedProcessIds() const override;
    bool isOutdated() const override { return m_runtime->isOutdated(); }
    void restart() override { m_runtime->leaveOutdated(); }
    void screensChanged() override { emit m_runtime->screensChanged(); }

    /** An app that was being signed out when the program ended must not open with the old sign-in. Bounded. */
    void waitUntilEmptied();

signals:
    void emptied(); ///< No profile of an app that stays is being emptied any more.

private:
    void eraseProfile(const QString& name, std::function<void(bool)> done);
    void saveUnfinished() const;

    const std::shared_ptr<Runtime> m_runtime; ///< Shared with the views. The last one to go closes the browser.
    const QString m_unfinishedFile;
    QStringList m_unfinished; ///< Profiles to delete until Edge confirms it. On disk too, for when the app ends before.
    std::vector<std::unique_ptr<ProfileEraser>> m_erasers;
    int m_emptying = 0;       ///< Erasers of profiles that stay in use.
};

} // namespace hub::webview2
