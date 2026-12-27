/**
 * @file DevToolsWindow.h
 * @brief Chromium's developer tools for one page, in a window of their own.
 */
#pragma once

#include <QWidget>

#include <memory>

class QWebEnginePage;
class QWebEngineProfile;
class QWebEngineView;

namespace hub
{

/** Works inside this process: no debugging port is opened. Must be destroyed before the page it inspects. */
class DevToolsWindow final : public QWidget
{
    Q_OBJECT

public:
    DevToolsWindow(QWebEnginePage& inspected, const QString& serviceName);
    ~DevToolsWindow() override;

signals:
    void closed();

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    // Destroyed from the last to the first. The tools get a profile of their own, in memory: they are not part of the
    // app, so they neither see its cookies nor leave anything in its folder.
    std::unique_ptr<QWebEngineProfile> m_profile;
    std::unique_ptr<QWebEnginePage> m_page;
    std::unique_ptr<QWebEngineView> m_view;
};

} // namespace hub
