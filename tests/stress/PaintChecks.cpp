/**
 * @file PaintChecks.cpp
 * @brief See PaintChecks.h.
 *
 * Complaints: "paint-fresh" (another picture than a new window has), "paint-screen" (pixels that nobody would paint now).
 *
 * Some things may differ and are left out one by one: the page, what the pointer or the keyboard is on, the message in the
 * title bar and an open list. The new window knows nothing of them.
 */
#include "PaintChecks.h"

#include "Controls.h"
#include "input/Input.h"

#include "app/HubApp.h"
#include "core/ConfigStore.h"
#include "ui/ThemeHost.h"
#include "ui/Views.h"
#include "ui/Windows.h"
#include "ui/controls/Rows.h"
#include "ui/panel/PanelRows.h"
#include "ui/window/MessageStrip.h"
#include "ui/window/Messages.h"
#include "ui/window/PageFrame.h"

#include <QAbstractAnimation>
#include <QAbstractButton>
#include <QApplication>
#include <QHash>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QScreen>
#include <QScrollBar>
#include <QWindow>

#include <algorithm>
#include <memory>

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

namespace
{

constexpr qint64 MegaByte = 1024 * 1024;
constexpr int RingRoom = 10;                                ///< A focus ring reaches this far out of its control.

/** The new window may ask for nothing. */
class NoActions : public HubActions
{
public:
    void selectService(const QString&) override {}
    void reorderServices(const QStringList&) override {}
    void setFolders(const QList<Folder>&, const QStringList&) override {}
    QString saveService(const ServiceDraft&) override { return {}; }
    void removeService(const QString&, bool) override {}
    void setServiceEnabled(const QString&, bool) override {}
    void setWhenUnused(const QString&, WhenUnused) override {}
    void setServiceNotifications(const QString&, const NotificationSettings&) override {}
    void setZoom(const QString&, double) override {}
    void sleepService(const QString&) override {}
    void clearData(const QString&) override {}
    void resetPermissions(const QString&) override {}
    void openInBrowser(const QString&) override {}
    void sendTestAlert(const QString&) override {}
    void addProgram(const QString&) override {}
    void openProgram(const QString&) override {}
    void removeProgram(const QString&) override {}
    void reload(bool) override {}
    void reloadService(const QString&) override {}
    void startAfresh(const QString&) override {}
    void goBack() override {}
    void goForward() override {}
    void goHome() override {}
    void find(const QString&, bool) override {}
    void openDevTools() override {}
    void changeSettings(const Settings&) override {}
    void encryptSignIns(bool) override {}
    void askForPassphrase(PassphraseStep) override {}
    void enterDockMode() override {}
    void enterFullMode() override {}
    void checkForUpdates() override {}
    void openUpdatePage() override {}
    void installUpdate() override {}
    void restartForUpdate() override {}
    void quit() override {}
};

QRect placeIn(const QWidget& window, const QWidget& widget) { return { widget.mapTo(&window, QPoint(0, 0)), widget.size() }; }

/** Glass over rows is made of several pictures, one on another, and where one of them is kept the last digit may be another. */
bool isNear(QRgb a, QRgb b) { return std::abs(qRed(a) - qRed(b)) <= 1 && std::abs(qGreen(a) - qGreen(b)) <= 1 && std::abs(qBlue(a) - qBlue(b)) <= 1; }

/** Where two pictures differ outside of `mask`, and in how many pixels. */
QRect difference(const QImage& a, const QImage& b, const QRegion& mask, int* count = nullptr)
{
    QRect different;
    if (count) { *count = 0; }
    if (a.size() != b.size()) { return { QPoint(0, 0), a.size().expandedTo(b.size()) }; }
    const QImage left = a.convertToFormat(QImage::Format_RGB32);
    const QImage right = b.convertToFormat(QImage::Format_RGB32);
    const double scale = a.devicePixelRatio();
    for (int y = 0; y < left.height(); ++y)
    {
        const auto* one = reinterpret_cast<const QRgb*>(left.constScanLine(y));
        const auto* other = reinterpret_cast<const QRgb*>(right.constScanLine(y));
        if (std::equal(one, one + left.width(), other)) { continue; }
        for (int x = 0; x < left.width(); ++x)
        {
            const QPoint at(int(x / scale), int(y / scale));
            if (one[x] == other[x] || isNear(one[x], other[x]) || mask.contains(at)) { continue; }
            different |= QRect(at, QSize(1, 1));
            if (count) { ++*count; }
        }
    }
    return different;
}

QImage sideBySide(const QImage& now, const QImage& then, const QRect& different)
{
    const double scale = now.devicePixelRatio();
    QImage both(now.width() + then.width() + 8, std::max(now.height(), then.height()), QImage::Format_RGB32);
    both.fill(Qt::magenta);
    QPainter painter(&both);
    QImage left = now, right = then;
    left.setDevicePixelRatio(1);
    right.setDevicePixelRatio(1);
    painter.drawImage(0, 0, left);
    painter.drawImage(left.width() + 8, 0, right);
    painter.setPen(Qt::red);
    const QRect marked = QRectF(different.x() * scale, different.y() * scale, different.width() * scale, different.height() * scale).toRect().adjusted(-3, -3, 3, 3);
    painter.drawRect(marked);
    painter.drawRect(marked.translated(left.width() + 8, 0));
    return both;
}

QString whatIsAt(const QWidget& window, const QRect& different)
{
    const QWidget* hit = window.childAt(different.center());
    return u"%1,%2 %3x%4, near %5"_s.arg(different.x()).arg(different.y()).arg(different.width()).arg(different.height()).arg(nameOf(hit ? hit : &window));
}

/** What the pointer or the keyboard is on, or a list that is open: a new window cannot know. */
QRegion passing(const QWidget& window)
{
    QRegion mask;
    for (const auto* one : window.findChildren<QWidget*>())
    {
        if (!one->isVisible()) { continue; }
        const bool isTouched = one->hasFocus() || (one->underMouse() && qobject_cast<const QAbstractButton*>(one));
        if (isTouched) { mask += placeIn(window, *one).adjusted(-RingRoom, -RingRoom, RingRoom, RingRoom); }
        // Shown while the pointer is in the list.
        if (qobject_cast<const QScrollBar*>(one)) { mask += placeIn(window, *one); }
        if (qobject_cast<const MessageStrip*>(one)) { mask += placeIn(window, *one); }
        if (const auto* list = qobject_cast<const OptionButton*>(one); list && list->isVisible()) { for (const auto* panel : window.findChildren<PanelView*>()) { mask += placeIn(window, *panel); } }
    }
    return mask;
}

/**
 * The panel remembers some things on purpose (see panel::Model): the order in which it found the apps, and figures that have
 * hardly changed. Here both windows get the same figures, and such that they lead to the order that is shown.
 */
HubSnapshot withOwnFigures(HubSnapshot snapshot, const MainWindow& window, qint64 largest)
{
    QList<const PanelRow*> rows;
    for (const auto* row : window.findChildren<PanelRow*>()) { if (row->item().kind == panel::Kind::App) { rows.append(row); } }
    std::ranges::sort(rows, {}, [&](const PanelRow* row) { return row->mapTo(&window, QPoint(0, 0)).y(); });
    qint64 megabytes = largest;
    snapshot.shellMemoryBytes = largest / 10 * MegaByte;
    snapshot.totalMemoryBytes = snapshot.shellMemoryBytes;
    for (ServiceRow& app : snapshot.services) { app.memoryBytes = -1; }
    for (const PanelRow* row : std::as_const(rows))
    {
        const auto app = std::ranges::find_if(snapshot.services, [&](const ServiceRow& one) { return one.service.id == row->item().action.app; });
        if (app == snapshot.services.end()) { continue; }
        app->memoryBytes = megabytes * MegaByte;
        snapshot.totalMemoryBytes += app->memoryBytes;
        megabytes -= 40;
    }
    return snapshot;
}

/**
 * The names of apps that rest stand in two columns, and on purpose the second one only ever moves out, so that it does not
 * jump back and forth as names come and go. When it stands further out than in a new window, or so far out that a name went to
 * the next line, the lines from there on are not compared.
 */
QRegion namesFurtherOut(const QWidget& window, const QWidget& fresh)
{
    const auto places = [](const QWidget& of)
    {
        QHash<QString, QPoint> found;
        for (const auto* row : of.findChildren<PanelRow*>()) { if (row->item().kind == panel::Kind::RestingApp) { found.insert(row->item().id, row->mapTo(&of, QPoint(0, 0))); } }
        return found;
    };
    const QHash<QString, QPoint> there = places(fresh);
    int top = window.height();
    const QHash<QString, QPoint> here = places(window);
    for (auto one = here.cbegin(); one != here.cend(); ++one) { if (there.contains(one.key()) && one->x() != there.value(one.key()).x()) { top = std::min(top, one->y()); } }
    const auto* const panel = window.findChild<PanelView*>();
    return top < window.height() && panel ? QRegion(placeIn(window, *panel) & QRect(0, top, window.width(), window.height() - top)) : QRegion();
}

/** What a figure has just begun, for example to fade in for the first time, arrives now. */
void arrive(const QWidget& window)
{
    QList<QPointer<QAbstractAnimation>> running;
    for (auto* one : window.findChildren<QAbstractAnimation*>()) { if (one->state() == QAbstractAnimation::Running && one->totalDuration() > 0) { running.append(one); } }
    for (const auto& one : std::as_const(running)) { if (one) { one->setCurrentTime(one->totalDuration()); } }
}

void compareWithNew(const HubApp& hub, PaintReport& report)
{
    MainWindow* const window = hub.mainWindow();
    if (!window || !window->isVisible() || window->isMinimized()) { return; }
    const auto* const panel = window->findChild<PanelView*>();
    const auto* const rail = window->findChild<RailView*>();
    auto* const frame = window->findChild<PageFrame*>();
    const auto* const title = window->findChild<TitleBarView*>();
    if (!rail || !frame || !title) { return; }

    static NoActions actions;
    const std::unique_ptr<MainWindow> fresh(MainWindow::create(actions));
    QWidget page;                                           // Given back below.
    HubSnapshot facts = withOwnFigures(hub.snapshot(), *window, 900);
    // Where the window cannot be moved without the system's title bar it has one, whatever the setting says.
    facts.settings.systemTitleBar = !window->windowFlags().testFlag(Qt::FramelessWindowHint);
    fresh->setMinimumSize(window->minimumSize().boundedTo(window->size())); // A small screen can press a window below its least size.
    fresh->resize(window->size());
    fresh->setContentsMargins(window->contentsMargins());   // Maximised on Windows its edges are out of sight, and stay empty.
    window->render(withOwnFigures(facts, *window, 2000));   // Far from both, so that no figure is kept.
    window->render(facts);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    arrive(*window);
    fresh->render(facts);
    if (frame->area().showsState()) { fresh->showPlaceholder({ .title = u"Not compared"_s }, nullptr); }
    else { fresh->showPage(&page); }
    if (fresh->isSidebarOpen() != window->isSidebarOpen()) { fresh->toggleSidebar(); }
    // For a message other parts of the title row may have made room.
    const auto message = window->findChild<Messages*>()->current();
    if (message) { fresh->showStatus(message->text, message->tone, { message->action, [] {} }); }
    fresh->grab();                                          // Everything finds its place, and only then can it be scrolled.
    if (auto* const other = fresh->findChild<PanelView*>(); other && panel) { other->setScrollPosition(panel->scrollPosition()); }
    fresh->findChild<RailView*>()->setScrollPosition(rail->scrollPosition());
    arrive(*fresh);

    QRegion mask = passing(*window) + placeIn(*window, *frame) + namesFurtherOut(*window, *fresh);
    // The new one is neither maximised nor searching, and it cannot be the active one or lose that.
    for (const auto* button : title->findChildren<QAbstractButton*>()) { if (button->accessibleName() == "Restore"_L1 || button->accessibleName() == "Find in page"_L1) { mask += placeIn(*window, *button).adjusted(-1, -1, 1, 1); } }
    if (!window->isActiveWindow()) { mask += placeIn(*window, *title); }
    // Nor can it have the keyboard: what has it stays where others go for a message, and moves what comes after it.
    const auto signs = title->findChildren<QAbstractButton*>();
    if (message && std::ranges::any_of(signs, &QWidget::hasFocus)) { mask += placeIn(*window, *title); }

    const QImage now = window->grab().toImage();
    const QImage then = fresh->grab().toImage();
    fresh->showPage(nullptr);
    window->render(hub.snapshot());
    arrive(*window);
    const QRect different = difference(now, then, mask);
    if (different.isEmpty()) { return; }
    report.complaints.append({ u"paint-fresh"_s, u"A new window looks different at "_s + whatIsAt(*window, different) });
    report.evidence = sideBySide(now, then, different);
}

void compareWithScreen(const Input& input, PaintReport& report)
{
    const QList<QWidget*> windows = windowsOnScreen();
    for (QWidget* window : windows)
    {
        const QString kind = windowKind(window);
        if (const QScreen* const on = window->screen(); on && window->windowHandle())
        {
            // Lists and further windows are put where the program thinks this one is, so it had better be right.
            const QPoint origin = on->geometry().topLeft();
            const double scale = window->devicePixelRatio();
            const QPoint thought = origin + (QPointF(window->mapToGlobal(QPoint(0, 0)) - origin) * scale).toPoint();
            const std::optional<QPoint> real = input.corner(*window->windowHandle());
            if (real && (*real - thought).manhattanLength() > 2 * scale)
            {
                report.complaints.append({ u"window-place"_s, u"The program has %1 at %2,%3 and the system has it at %4,%5"_s.arg(kind).arg(thought.x()).arg(thought.y()).arg(real->x()).arg(real->y()) });
            }
        }
        if (kind != "main"_L1 && kind != "bubble"_L1 && kind != "strip"_L1) { continue; }
        const QRect place(window->mapToGlobal(QPoint(0, 0)), window->size());
        QScreen* const screen = window->screen();
        if (!screen || !screen->geometry().contains(place)) { continue; }
        // Without a desktop each window has its own picture; on one they can lie over each other, and some are cut to a shape.
        const bool alone = QGuiApplication::platformName() == "offscreen"_L1;
        QRegion mask = window->mask().isEmpty() ? QRegion() : QRegion(window->rect()) - window->mask();
        const std::optional<QRegion> above = alone || !window->windowHandle() ? QRegion() : input.above(*window->windowHandle());
        if (above) { mask += *above; }
        else { for (const QWidget* other : QApplication::topLevelWidgets()) { if (other != window && other->isVisible()) { mask += other->frameGeometry().translated(-place.topLeft()); } } }
        for (const auto* area : window->findChildren<PageArea*>()) { mask += placeIn(*window, *area); }
        if (QGuiApplication::platformName() == "windows"_L1 && !window->isMaximized())
        {
            // Windows itself rounds the corners and draws a line along the edge.
            const QRect all = window->rect();
            constexpr int Round = 9;
            mask += QRegion(all) - QRegion(all.adjusted(1, 1, -1, -1));
            for (const int x : { 0, all.width() - Round }) { for (const int y : { 0, all.height() - Round }) { mask += QRect(x, y, Round, Round); } }
        }
        const QPoint corner = place.topLeft() - screen->geometry().topLeft();
        const QImage seen = (alone ? screen->grabWindow(window->winId()) : screen->grabWindow(0, corner.x(), corner.y(), place.width(), place.height())).toImage();
        if (seen.isNull()) { continue; }
        const QImage painted = window->grab().toImage();
        int count = 0;
        const QRect different = difference(seen, painted, mask, &count);
        if (different.isEmpty()) { continue; }
        report.complaints.append({ u"paint-screen"_s, u"The screen shows something else than %1 would paint now, %2 pixels at %3"_s.arg(kind).arg(count).arg(whatIsAt(*window, different)) });
        if (report.evidence.isNull()) { report.evidence = sideBySide(seen, painted, different); }
    }
}

} // namespace

PaintReport lookAtPaint(const HubApp& hub, const Input& input)
{
    PaintReport report;
    compareWithScreen(input, report);                              // First: the other one makes the window draw again.
    if (report.complaints.isEmpty()) { compareWithNew(hub, report); }
    return report;
}

} // namespace stress
