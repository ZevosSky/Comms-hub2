/**
 * @file PopupWindow.cpp
 * @brief A window opened by a page: the page, the system's own frame, and a title that starts with the real host, or says
 *        that there is none.
 */
#include "engine/WebView.h"
#include "core/Geometry.h"
#include "platform/InnerSize.h"
#include "ui/Format.h"
#include "ui/Windows.h"

#include <QBoxLayout>
#include <QCloseEvent>
#include <QIcon>
#include <QMetaMethod>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <utility>

namespace hub
{

struct PopupWindow::Private
{
    std::unique_ptr<WebView> view;
    QString serviceName;
    bool decided = false;  ///< Nobody has to be asked any more.
    bool reported = false; ///< closed() was emitted.

    /**
     * The address first, because a title bar cuts the end, and a page's own title could pass for one. An empty window has
     * none: whatever frame opened it writes its content, so our own words come first and name the app.
     */
    QString title() const
    {
        const QUrl url = view->url();
        const QString host = format::shortHost(url);
        const QString page = format::singleLine(view->title(), 120);
        const QString app = format::singleLine(serviceName, 80);
        QStringList parts;
        if (host.isEmpty()) { parts.append(QStringLiteral("No address, opened by ") + app); }
        else { parts.append(url.scheme() == QLatin1String("https") ? host : QStringLiteral("Not secure: ") + host); }
        if (!page.isEmpty() && page != host) { parts.append(page); }
        if (!host.isEmpty()) { parts.append(app); }
        // "[*]" is Qt's place for the "modified" star and would vanish from the text.
        return parts.join(QStringLiteral(" — ")).replace(QLatin1String("[*]"), QLatin1String("[*][*]"));
    }
};

PopupWindow::PopupWindow(std::unique_ptr<WebView> view, const QString& serviceName, const QIcon& icon, const QRect& bounds)
    : QWidget(nullptr, Qt::Window), d(std::make_unique<Private>())
{
    d->view = std::move(view);
    d->serviceName = serviceName;
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowIcon(icon);
    setMinimumSize(geometry::PopupMinimum);
    // move() places the frame and not the page, so the title bar and its close button stay on the screen.
    resize(bounds.size());
    move(bounds.topLeft());

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(d->view->widget());

    const auto refreshTitle = [this] { setWindowTitle(d->title()); };
    connect(d->view.get(), &WebView::titleChanged, this, refreshTitle);
    connect(d->view.get(), &WebView::urlChanged, this, refreshTitle);
    // A dead renderer cannot come back in a popup. Queued: the view is still inside its own signal here.
    connect(d->view.get(), &WebView::rendererGone, this, &PopupWindow::closeNow, Qt::QueuedConnection);
    refreshTitle();
}

PopupWindow::~PopupWindow()
{
    // The view owns its widget, so it must go before Qt deletes this window's children.
    if (d->view)
    {
        disconnect(d->view.get(), nullptr, this, nullptr);
        if (QWidget* page = d->view->widget())
        {
            page->hide();
            page->setParent(nullptr);
        }
        d->view.reset();
    }
    if (!std::exchange(d->reported, true)) { emit closed(); }
}

WebView* PopupWindow::view() const
{
    return d->view.get();
}

void PopupWindow::closeNow()
{
    d->decided = true;
    close();
}

bool PopupWindow::event(QEvent* event)
{
    if (event->type() == QEvent::Resize || event->type() == QEvent::DevicePixelRatioChange) { fitPageSoon(); }
    return QWidget::event(event);
}

bool PopupWindow::nativeEvent([[maybe_unused]] const QByteArray& type, [[maybe_unused]] void* message, qintptr*)
{
#ifdef Q_OS_WIN
    if (static_cast<const MSG*>(message)->message == WM_SIZE) { fitPageSoon(); }
#endif
    return false;
}

/**
 * Later, when Qt has made up its mind about the size, too. Not in geometry::wholePixels() as in the main window: nothing hides
 * the strip here that this would leave beside the page, and it is wider than what is cut off without it.
 */
void PopupWindow::fitPageSoon()
{
    QMetaObject::invokeMethod(this, [this] { setContentsMargins(geometry::hiddenPart(size(), inner::pixels(*this), devicePixelRatioF())); },
                              Qt::QueuedConnection);
}

void PopupWindow::closeEvent(QCloseEvent* event)
{
    static const QMetaMethod request = QMetaMethod::fromSignal(&PopupWindow::closeRequested);
    if (!d->decided && isSignalConnected(request))
    {
        event->ignore();
        emit closeRequested();
        return;
    }
    event->accept();
    if (!std::exchange(d->reported, true)) { emit closed(); }
}

} // namespace hub
