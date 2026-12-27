/**
 * @file WebView2Engine.h
 * @brief Engine on Microsoft Edge WebView2: one environment, one named profile per app.
 */
#pragma once

#include "engine/Engine.h"
#include "engine/webview2/WebView2ProfileEraser.h"
#include "engine/webview2/WebView2Runtime.h"

#include <memory>
#include <vector>

namespace hub::webview2
{

/** The profile that belongs to a service id. Different ids never share one, also not when only their case differs. */
QString profileNameFor(const QString& serviceId);

class WebView2Engine final : public Engine
{
    Q_OBJECT

public:
    explicit WebView2Engine(std::shared_ptr<Runtime> runtime) : m_runtime(std::move(runtime)), m_version(m_runtime->version()) {}

    QString description() const override;
    std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate& delegate) override;
    void releaseProfile(const QString& serviceId) override;
    void deleteProfileData(const QString& serviceId, std::function<void(bool)> done) override;
    QList<qint64> sharedProcessIds() const override;

private:
    const std::shared_ptr<Runtime> m_runtime; ///< Shared with the views. The last one to go closes the browser.
    const QString m_version;
    std::vector<std::unique_ptr<ProfileEraser>> m_erasers;
};

} // namespace hub::webview2
