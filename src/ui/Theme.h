/**
 * @file Theme.h
 * @brief How everything looks: colours, type, measures, motion, small shapes, and which widgets draw the big parts.
 *
 * A Theme never changes after it was made. Another theme, light or dark, or another text size means another Theme object,
 * so there is one way in which a look can change: ThemeHost swaps the object and says changed(), and every window makes
 * its views again. Only the active one exists.
 *
 * Who owns what: ThemeHost owns the Theme. A view asks theme::current() while it paints or measures and never keeps a
 * pointer or a copy. What the program shows (PanelModel, RailModel, Words) is not the theme's business.
 *
 * The functions below are the shared default. A theme overrides only what it draws differently: a colour, a switch, or
 * with the create functions a whole view, made as freely as it likes against the interfaces in Views.h.
 */
#pragma once

#include "core/Types.h"

#include <QColor>
#include <QEasingCurve>
#include <QFont>
#include <QPalette>
#include <QRectF>
#include <QStringList>

#include <memory>

class QPainter;
class QWidget;

namespace hub
{

class PanelView;
class RailView;
class TitleBarView;
class FindBarView;
class PageStateView;
class DockStripView;
class BubbleBarView;
class AppFormView;
class HubActions;
namespace rail { struct Tile; }

/** The names say what a colour is for. On both palettes ink and quiet reach 4.5:1 on frame, group, chosen and field. */
struct Colours
{
    QColor frame;       ///< The one ground of title bar, rail and panel.
    QColor group;       ///< What runs or can be switched; also dialogs and page states.
    QColor chosen;      ///< The open app, a chosen option, an active sign.
    QColor field;       ///< A text field on a group.
    QColor ink;
    QColor quiet;       ///< Secondary text and signs.
    QColor onInk;       ///< Text on a solid main button.
    QColor key;         ///< The ground of a command, translucent; then hovered and pressed.
    QColor keyOver;
    QColor keyDown;
    QColor over;        ///< A hovered row, translucent.
    QColor off;         ///< A switch that is off, and its knob.
    QColor offKnob;
    QColor red;         ///< Unread counts and failures, nothing else.
    QColor onRed;
    QColor bad;         ///< Text about a failure.
    QColor shade;       ///< Over a window behind a dialog, where nothing of a page is.
    QColor closeOver;   ///< The close button of the window under the pointer.
};

enum class Text { Small, Body, Title, Page };

/** In logical pixels for a text size of 100 %. Read them through Theme::measure() where they hold text. */
struct Measures
{
    int small = 13;
    int body = 14;
    int title = 18;
    int page = 26;
    int smallLine = 18;         ///< Line heights.
    int line = 20;
    int titleLine = 24;
    int pageLine = 32;
    int rail = 56;
    int titleBar = 44;
    int panel = 336;
    int inset = 6;              ///< The page's distance from the window's right and lower edge.
    int pageRadius = 8;
    int findBar = 46;
    int dockStrip = 56;
    int tile = 48;              ///< One app in the rail; its icon and the plate behind it.
    int tileIcon = 32;
    int plate = 44;
    double plateRadius = 14;
    int row = 34;
    double rowRadius = 8;
    double groundRadius = 12;
    int command = 26;
    double commandRadius = 8;
    int button = 34;            ///< The main buttons of dialogs and page states.
    double buttonRadius = 10;
    int field = 34;
    QSize toggle { 36, 20 };
    int margin = 20;            ///< Left edge of the panel's text.
};

struct Motion
{
    int quick = 120;            ///< A ground, a tone.
    int move = 180;             ///< A knob, a list, the find bar.
    int slide = 220;            ///< The panel and the page, the plate in the rail.
    QEasingCurve out;           ///< For what arrives or moves.
    QEasingCurve in;            ///< For what leaves.
};

struct ControlState
{
    bool enabled = true;
    bool over = false;
    bool down = false;
    bool focus = false;         ///< From the keyboard.
    bool chosen = false;
    double warmth = -1.0;       ///< How far the ground has come from rest (0) by `over` (1) to `down` (2). -1: it does not move.
};

/** What of an app's tile is on its way. */
struct TileMotion
{
    double pulse = 0.0;         ///< 0 .. 1 and back while the app loads.
    double rest = 0.0;          ///< 0 awake .. 1 asleep or not opened yet.
    double mark = 1.0;          ///< How far a new count or failure mark has appeared.
};

/** Which ground a button has. */
enum class ButtonLook { Command, Large, Main, Sign };

/** How an app's picture is drawn. Part of the key under which it is cached. */
struct IconLook
{
    double radius = 0.25;       ///< Of its side.
    double saturation = 1.0;
    double opacity = 1.0;
};

class Theme
{
public:
    /** What a theme is made for. */
    struct Setting
    {
        bool dark = false;
        double textScale = 1.0; ///< 1.0 .. 1.5, from the system's text size.
        bool operator==(const Setting&) const = default;
    };

    explicit Theme(const Setting& setting);
    virtual ~Theme();
    Theme(const Theme&) = delete;
    Theme& operator=(const Theme&) = delete;

    const Setting& setting() const { return m_setting; }
    const Colours& colours() const { return m_colours; }
    const Measures& measures() const { return m_measures; }
    const Motion& motion() const { return m_motion; }
    /** A length that holds text: grows with the text size. */
    int measure(double pixels) const;
    int line(Text text) const;                                  ///< Its line height, already at the text's size.
    /** The two bars keep their height while the text grows, until two lines of a message or the text field need more. */
    virtual int titleBarHeight() const;
    virtual int findBarHeight() const;

    virtual QFont font(Text text, bool strong = false) const;
    virtual QStringList fontFiles() const;                      ///< In the resources. Loaded while the theme is active.
    virtual QColor appColour(const Service& service) const;     ///< The app's own colour, readable as a mark on the frame.
    virtual IconLook iconLook(bool resting) const;

    // Small shapes. Each paints into the rectangle it is given and changes nothing else on the painter.
    virtual void paintButton(QPainter& painter, const QRectF& rect, ButtonLook look, const ControlState& state) const;
    virtual QColor buttonText(ButtonLook look, const ControlState& state) const;
    /** `position` runs from 0 (off) to 1 (on). */
    virtual void paintSwitch(QPainter& painter, const QRectF& rect, double position, const ControlState& state) const;
    virtual void paintFocus(QPainter& painter, const QRectF& rect, double radius) const;
    virtual QSizeF countSize(const QString& text) const;
    /** A red count, or "!" for a failure. `ring` separates it from the icon below; invalid for none. */
    virtual void paintCount(QPainter& painter, const QRectF& rect, const QString& text, const QColor& ring) const;
    /** One app of the rail or the dock's strip, without the plate behind it. */
    virtual void paintTile(QPainter& painter, const QRectF& rect, const rail::Tile& tile, const ControlState& state, const TileMotion& motion) const;
    virtual void paintPlate(QPainter& painter, const QRectF& tile, const ControlState& state, const Service* service) const;

    /** For what Qt draws itself: menus, tooltips, questions and the dialogs of the page engine. */
    virtual QPalette palette() const;
    virtual QString styleSheet() const;

    // Whole views. The caller owns the result, and its window is the parent.
    virtual std::unique_ptr<PanelView> createPanel(QWidget* parent) const;
    virtual std::unique_ptr<RailView> createRail(HubActions& actions, QWidget* parent) const;
    virtual std::unique_ptr<TitleBarView> createTitleBar(QWidget* parent) const;
    virtual std::unique_ptr<FindBarView> createFindBar(QWidget* parent) const;
    virtual std::unique_ptr<PageStateView> createPageState(QWidget* parent) const;
    virtual std::unique_ptr<DockStripView> createDockStrip(HubActions& actions, QWidget* parent) const;
    virtual std::unique_ptr<BubbleBarView> createBubbleBar(QWidget* parent) const;
    virtual std::unique_ptr<AppFormView> createAppForm(QWidget* parent) const;

protected:
    Colours m_colours;          // Set by the constructor of the theme, then never again.
    Measures m_measures;
    Motion m_motion;

private:
    Setting m_setting;
};

/** One line of the table of themes. */
struct ThemeEntry
{
    QString id;                 ///< In the settings file. Never changes.
    QString name;               ///< In the settings panel.
    std::unique_ptr<Theme> (*create)(const Theme::Setting& setting);
};

namespace theme
{

/** The active theme. Valid from the start of ThemeHost to its end, but only until the next changed(). */
const Theme& current();

inline const Colours& colours() { return current().colours(); }
inline const Measures& measures() { return current().measures(); }

QColor withAlpha(QColor color, double alpha);
/** The ground for a state: one of the three, or between two of them on the way. All three are the same ink, more or less of it. */
QColor warmed(const ControlState& state, const QColor& rest, const QColor& over, const QColor& down);
/** `share` of `over` on top of `base`. */
QColor mix(const QColor& base, const QColor& over, double share);
void fillRounded(QPainter& painter, const QRectF& rect, double radius, const QColor& colour);

/** Reads a short message out in a screen reader. Does nothing when none is running. */
void announce(QWidget* source, const QString& text, bool urgent);

} // namespace theme

} // namespace hub
