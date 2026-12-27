/**
 * @file DevToolsWindow.cpp
 * @brief Developer tools window.
 */
#include "engine/qtwebengine/DevToolsWindow.h"

#include <QCloseEvent>
#include <QVBoxLayout>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineView>

using namespace Qt::StringLiterals;

namespace hub
{

DevToolsWindow::DevToolsWindow(QWebEnginePage& inspected, const QString& serviceName)
    : m_profile(std::make_unique<QWebEngineProfile>()),
      m_page(std::make_unique<QWebEnginePage>(m_profile.get())),
      m_view(std::make_unique<QWebEngineView>())
{
    m_profile->settings()->setUnknownUrlSchemePolicy(QWebEngineSettings::DisallowUnknownUrlSchemes);
    m_profile->settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, false);
    m_view->setPage(m_page.get());
    m_page->setInspectedPage(&inspected);
    m_page->setBackgroundColor(palette().color(QPalette::Window)); // Before the tools have drawn anything.

    setWindowTitle(u"Developer tools - %1"_s.arg(serviceName));
    resize(1000, 700);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_view.get());
}

DevToolsWindow::~DevToolsWindow()
{
    m_page->setInspectedPage(nullptr);
}

void DevToolsWindow::closeEvent(QCloseEvent* event)
{
    event->accept();
    emit closed();
}

} // namespace hub
