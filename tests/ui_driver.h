/**
 * @file ui_driver.h
 * @brief What the tests of the windows share: a page to show, a window with a fake application behind it, and ways to
 * find and press things.
 *
 * Set COMMSHUB_SHOTS to a folder to also save pictures of every window there.
 */
#pragma once

#include "FakeDockStage.h"
#include "engine/WebView.h"
#include "ui/ThemeHost.h"
#include "ui/Motion.h"
#include "ui/Views.h"
#include "ui/Windows.h"
#include "ui/controls/Scroll.h"
#include "ui/panel/PanelRows.h"
#include "ui/window/ServiceList.h"
#include "ui_preview.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDir>
#include <QHelpEvent>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QTest>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <memory>

namespace driver
{

using namespace hub;
using preview::Application;

/** A page widget that is easy to recognise in a picture. */
class FakePage : public QWidget
{
public:
    FakePage() { setFocusPolicy(Qt::StrongFocus); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::white);
        painter.setPen(QColor(0x64, 0x74, 0x8b));
        painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("(web page)"));
    }
};

class FakeView : public WebView
{
public:
    explicit FakeView(bool* destroyed) : m_destroyed(destroyed), m_widget(std::make_unique<FakePage>()) {}
    ~FakeView() override
    {
        // The real engines tear their widget down here; it must still exist and must not have been deleted by a parent.
        QVERIFY(m_widgetGuard);
        QVERIFY(!m_widget->parentWidget());
        *m_destroyed = true;
    }
    QWidget* widget() override { return m_widget.get(); }
    void load(const QUrl& url) override { m_url = url; emit urlChanged(url); }
    void reload(bool) override {}
    void reloadWithForm(bool) override {}
    void back() override {}
    void forward() override {}
    bool canGoBack() const override { return false; }
    bool canGoForward() const override { return false; }
    QUrl url() const override { return m_url; }
    QString title() const override { return m_title; }
    bool isAudible() const override { return false; }
    void setZoom(double) override {}
    void find(const QString&, bool) override {}
    void openDevTools() override {}
    void focusPage() override {}
    void setPace(Pace) override {}
    void queryGuestState(bool, int, std::function<void(GuestState)>) override {}
    QList<qint64> processIds() const override { return {}; }
    void setTitle(const QString& title) { m_title = title; emit titleChanged(title); }

private:
    bool* m_destroyed;
    QUrl m_url;
    QString m_title;
    std::unique_ptr<FakePage> m_widget;
    QPointer<QWidget> m_widgetGuard = m_widget.get();
};

inline AppTile* tile(QWidget* window, const QString& id)
{
    for (AppTile* button : window->findChildren<AppTile*>()) { if (button->id() == id && !button->isHidden()) { return button; } }
    return nullptr;
}

/** Waits until nothing slides or fades any more. */
inline bool atRest(QWidget* window)
{
    return QTest::qWaitFor([&] { return std::ranges::none_of(window->findChildren<Tween*>(), [](const Tween* one) { return one->isMoving(); }); }, 2000);
}

/** The ids of the apps in the rail or the strip, from top to bottom, once they have arrived there. */
inline QStringList railOrder(QWidget* window)
{
    if (!atRest(window)) { return {}; }
    QList<AppTile*> tiles = window->findChildren<AppTile*>();
    tiles.removeIf([](AppTile* button) { return button->isHidden(); });
    std::sort(tiles.begin(), tiles.end(), [](AppTile* a, AppTile* b) { return a->y() < b->y(); });
    QStringList ids;
    for (AppTile* button : tiles) { ids.append(button->id()); }
    return ids;
}

/** A row of the panel by the id of its item. */
inline PanelRow* row(QWidget* window, const QString& id)
{
    for (PanelRow* candidate : window->findChildren<PanelRow*>()) { if (candidate->item().id == id && candidate->isVisible()) { return candidate; } }
    return nullptr;
}

/** A visible button by accessible name or, without one, by its text. */
template <typename Button = QAbstractButton> Button* buttonNamed(QWidget* root, const QString& name)
{
    for (Button* button : root->findChildren<Button*>())
    {
        const QString label = button->accessibleName().isEmpty() ? button->text() : button->accessibleName();
        if (label == name && button->isVisible()) { return button; }
    }
    return nullptr;
}

/** One of the dock's windows by its title. */
inline QWidget* topLevel(const QString& title)
{
    for (QWidget* widget : QApplication::topLevelWidgets())
    {
        if (widget->isWindow() && widget->windowTitle() == title && widget->windowType() == Qt::Tool) { return widget; }
    }
    return nullptr;
}

/** Runs the event loop once and carries out every pending deleteLater(). */
inline void settle()
{
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}

/** What a pointer in the middle of it hits: something else may lie on top. Scrolls to it first, as a user has to. */
inline QWidget* hitAt(QWidget* widget)
{
    for (QWidget* parent = widget->parentWidget(); parent; parent = parent->parentWidget())
    {
        // Ours knows what its rows go under at both ends.
        if (auto* ours = qobject_cast<QuietScroll*>(parent)) { ours->reveal(QRect(widget->mapTo(ours->widget(), QPoint()), widget->size()), 8); }
        else if (auto* area = qobject_cast<QScrollArea*>(parent)) { area->ensureWidgetVisible(widget); }
    }
    QWidget* window = widget->window();
    QWidget* hit = window->childAt(widget->mapTo(window, widget->rect().center()));
    return hit ? hit : window;
}

inline void click(QWidget* widget)
{
    if (!widget) { QFAIL("There is nothing to click."); }
    QWidget* hit = hitAt(widget);
    if (hit != widget && !widget->isAncestorOf(hit)) { QFAIL(qPrintable(QStringLiteral("%1 lies on \"%2\".").arg(QLatin1String(hit->metaObject()->className()), widget->accessibleName()))); }
    QTest::mouseClick(hit, Qt::LeftButton, {}, hit->mapFrom(widget, widget->rect().center()));
}

/** Clicks on one place of the screen, on whatever is there each time, as fast as asked for and the way the window system does. */
class Hand
{
public:
    explicit Hand(const QWidget* widget) : Hand(widget->mapToGlobal(widget->rect().center())) {}
    explicit Hand(const QPoint& place) : m_place(place) {}

    void click(int msAfterTheLast = 100)
    {
        QTest::lastMouseTimestamp += msAfterTheLast;
        send(QEvent::MouseButtonPress);
        send(QEvent::MouseButtonRelease);
    }

private:
    void send(QEvent::Type type) const
    {
        const QWidget* const window = QApplication::topLevelAt(m_place);
        if (!window) { return; }
        const bool down = type == QEvent::MouseButtonPress;
        qt_handleMouseEvent(window->windowHandle(), window->mapFromGlobal(m_place), m_place, down ? Qt::LeftButton : Qt::NoButton, Qt::LeftButton, type, {}, QTest::lastMouseTimestamp);
        QCoreApplication::processEvents();
    }

    QPoint m_place;
};

/** Every text that is on the screen as a child widget says it, for "does it say so anywhere". */
template <typename Widget> bool shows(QWidget* root, const QString& text)
{
    return std::ranges::any_of(root->findChildren<Widget*>(), [&](const Widget* widget) { return widget->isVisible() && widget->text().contains(text); });
}

/** For initTestCase_data(): every test of the class runs once in each theme. */
inline void eachTheme()
{
    QTest::addColumn<QString>("theme");
    for (const ThemeEntry& entry : ThemeHost::table()) { QTest::newRow(qPrintable(entry.id)) << entry.id; }
}

inline void wear(const QString& theme, Appearance appearance = Appearance::Dark)
{
    Settings settings;
    settings.theme = theme;
    settings.appearance = appearance;
    ThemeHost::instance().apply(settings);
}

/** The full window in front of a fake application. */
struct Shell
{
    Application app;
    std::unique_ptr<MainWindow> window;

    explicit Shell(bool panel = true, QSize size = { 1280, 820 }, const HubSnapshot& snapshot = preview::sample())
    {
        app.snapshot = snapshot;
        app.snapshot.settings.sidebarCollapsed = !panel;
        app.snapshot.settings.theme = ThemeHost::instance().themeId();
        window.reset(MainWindow::create(app));
        window->resize(size);
        app.hosts = { window.get() };
        app.draw();
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window.get()));
    }
    ~Shell() { app.hosts.clear(); }
};

/** The dock in front of a fake application, on a desktop that does what it is told. */
struct Dock
{
    Application app;
    ScreenWatch screens;
    FakeDockStage stage { screens };
    std::unique_ptr<DockUi> dock;

    explicit Dock(const HubSnapshot& snapshot = preview::sample())
    {
        app.snapshot = snapshot;
        dock.reset(DockUi::create(app, stage, nullptr));
        app.hosts = { dock.get() };
        app.draw();
    }
    ~Dock() { app.hosts.clear(); }
};

inline const QString Handle = QStringLiteral("Comms Hub Dock Trigger");
inline const QString Strip = QStringLiteral("Comms Hub Dock");
inline const QString Bubble = QStringLiteral("Comms Hub");

/** What one sees of the bubble. Its window reaches below the strip, where a shape cuts it off. */
inline QRect seen(const QWidget* bubble) { return bubble->mask().boundingRect().translated(bubble->pos()); }

/** All four edges of a page lie on whole pixels of the screen: then an engine lays it out for exactly the pixels that it has. */
inline bool isOnWholePixels(const QWidget* page)
{
    const QRect place(page->mapTo(page->window(), QPoint(0, 0)), page->size());
    const double scale = page->devicePixelRatioF();
    const auto whole = [scale](int edge) { return edge * scale == std::floor(edge * scale); };
    return !place.isEmpty() && whole(place.x()) && whole(place.y()) && whole(place.width()) && whole(place.height());
}

inline void shoot(QWidget* widget, const QString& name)
{
    const QString folder = qEnvironmentVariable("COMMSHUB_SHOTS");
    if (folder.isEmpty()) { return; }
    QTest::qWait(350); // Everything that moves has arrived by then.
    QVERIFY(widget->grab().save(QDir(folder).filePath(name + QStringLiteral(".png"))));
}

/** Several windows as they stand on the screen, with the shapes that were cut out of them, above a plain desktop. */
inline void shootScreen(const QList<QWidget*>& windows, const QString& name)
{
    const QString folder = qEnvironmentVariable("COMMSHUB_SHOTS");
    if (folder.isEmpty()) { return; }
    QTest::qWait(350);
    const QScreen* screen = windows.constFirst()->screen();
    QPixmap desktop(screen->size() * windows.constFirst()->devicePixelRatio());
    desktop.setDevicePixelRatio(windows.constFirst()->devicePixelRatio());
    desktop.fill(QColor(0x54, 0x67, 0x7e));
    QPainter painter(&desktop);
    for (QWidget* window : windows)
    {
        painter.save();
        painter.translate(window->pos());
        if (!window->mask().isEmpty()) { painter.setClipRegion(window->mask()); }
        painter.drawPixmap(0, 0, window->grab());
        painter.restore();
    }
    painter.end();
    QVERIFY(desktop.save(QDir(folder).filePath(name + QStringLiteral(".png"))));
}

/** What appears when the pointer rests on `widget`. */
inline QWidget* showTip(QWidget* widget)
{
    QToolTip::hideText();
    QTest::qWait(400);
    QHelpEvent help(QEvent::ToolTip, widget->rect().center(), widget->mapToGlobal(widget->rect().center()));
    QApplication::sendEvent(widget, &help);
    const QWidgetList all = QApplication::topLevelWidgets();
    const auto tip = std::ranges::find_if(all, [](const QWidget* one) { return one->inherits("QTipLabel") && one->isVisible(); });
    return tip == all.end() ? nullptr : *tip;
}

/** WCAG 2. */
inline double luminance(const QColor& colour)
{
    const auto part = [](double value) { return value <= 0.03928 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4); };
    return 0.2126 * part(colour.redF()) + 0.7152 * part(colour.greenF()) + 0.0722 * part(colour.blueF());
}

inline double contrast(const QColor& a, const QColor& b)
{
    const double one = luminance(a) + 0.05;
    const double two = luminance(b) + 0.05;
    return std::max(one, two) / std::min(one, two);
}

/** Whatever a test opened must be gone: a window that outlives its owner is a leak. */
inline void expectNoWindows()
{
    settle();
    for (const QWidget* widget : QApplication::topLevelWidgets())
    {
        QVERIFY2(!widget->isVisible(), qPrintable(widget->windowTitle() + QLatin1String(widget->metaObject()->className())));
    }
}

} // namespace driver
