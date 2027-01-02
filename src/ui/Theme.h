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
#include <QPoint>
#include <QRectF>
#include <QSize>
#include <QStringList>

#include <array>
#include <functional>
#include <memory>

class QPaintEvent;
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
class AppPickerView;
class AppFormView;
class HubActions;
namespace rail { struct Tile; }

/** The names say what a colour is for. On both palettes ink and quiet reach 4.5:1 on frame, group, chosen, picked and field. */
struct Colours
{
    QColor frame;       ///< The one ground of title bar, rail and panel.
    QColor group;       ///< What runs or can be switched; also dialogs and page states.
    QColor chosen;      ///< The open app, an active sign.
    QColor picked;      ///< The same on a group: a chosen picture, tab or menu entry.
    QColor field;       ///< A text field on a group.
    QColor ink;
    QColor quiet;       ///< Secondary text and signs.
    QColor value;       ///< What a setting stands at, where it can't be pressed.
    QColor onInk;       ///< Text on a solid main button.
    QColor key;         ///< The ground of a command, translucent; then hovered and pressed.
    QColor keyOver;
    QColor keyDown;
    QColor over;        ///< A hovered row, translucent.
    QColor thumb;       ///< Of a scroll bar.
    QColor track;       ///< Below the line that runs while a page comes.
    QColor off;         ///< A switch that is off, and its knob.
    QColor offKnob;
    QColor red;         ///< Unread counts and failures, nothing else.
    QColor onRed;
    QColor alarm;       ///< The mark of a warning, or of an app that has trouble.
    QColor onAlarm;
    QColor bad;         ///< Text about a failure.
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
    int count = 13;             ///< The figures of a count beside or on an icon.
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
    QPoint tileMark { 7, 5 };   ///< How far a count stands out of the icon, to the right and up; a failure mark down.
    int row = 34;
    double rowRadius = 8;
    double groundRadius = 12;
    double sheetRadius = 14;    ///< Of dialogs and questions.
    int command = 26;
    double commandRadius = 8;
    int commandPadding = 8;
    int commandReach = 0;       ///< How far its ground stands out beyond the text's edge, where the word itself stands on it.
    int commandGlyph = 0;       ///< The sign before the word of a command. 0: words alone.
    int button = 34;            ///< The main buttons of dialogs and page states.
    double buttonRadius = 10;
    QSize sign { 32, 32 };      ///< A button that is only a sign, and the drawing in it.
    int signGlyph = 18;
    double glyphLine = 0;       ///< Width of the signs' lines at every size. 0: it grows with them.
    bool arrows = false;        ///< One up and one down are arrows, not angles.
    int step = 0;               ///< Width of each of the two buttons of a stepper. 0: they share the column of commands.
    int stepReach = 0;          ///< How far those reach beyond the text's right edge, for the empty rim of a sign.
    int field = 34;
    int fieldPadding = 10;
    QSize toggle { 36, 20 };
    int margin = 20;            ///< Left edge of the panel's text.
};

struct Motion
{
    int quick = 120;            ///< A ground, a tone.
    int move = 180;             ///< A knob, a list, the find bar.
    int slide = 220;            ///< The panel and the page, the plate in the rail.
    int wait = 900;             ///< One turn of what says that an app loads,
    int waitStep = 100;         ///< and the time from one picture of it to the next. What travels needs shorter ones than what fades.
    QPoint come { 0, 0 };       ///< From how far new words move to their place while they appear.
    QPoint sheet { 0, 8 };      ///< The same for a dialog.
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
    bool paired = false;        ///< One of two on a shelf that is no higher than they are.
    double warmth = -1.0;       ///< How far the ground has come from rest (0) by `over` (1) to `down` (2). -1: it does not move.
};

/** What of an app's tile is on its way. */
struct TileMotion
{
    double run = -1.0;          ///< 0 .. 1, again and again, while the app loads. -1: nothing moves.
    double rest = 0.0;          ///< 0 awake .. 1 asleep or not opened yet.
    double mark = 1.0;          ///< How far a new count or failure mark has appeared.
};

/** What is not the same for every drop, in a theme that has drops. */
struct DropLook
{
    QColor trace {};            ///< The colour of the app it lies below. Invalid: none.
    double bend = 1.0;          ///< How much of the whole. Less near both ends of its way, so that nothing jumps.
};

/** Which ground a button has. Less and More are the two halves of a stepper. */
enum class ButtonLook { Command, Large, Main, Sign, Less, More };

/** How an app's picture is drawn. Part of the key under which it is cached. */
struct IconLook
{
    double radius = 0.25;       ///< Of its side.
    double saturation = 1.0;
    double opacity = 1.0;
};

/** The apps' own colours, readable as a mark on the frame. */
struct AppColours
{
    QRgb gmail = 0xffd9691e;
    QRgb calendar = 0xff2d70dc;
    QRgb tasks = 0xff1f8a80;
    QRgb discord = 0xff5865f2;
    QRgb messenger = 0xff1e8fe0;
    QRgb slack = 0xffa8488a;
    QRgb teams = 0xff6f6adf;
    std::array<QRgb, 6> others { 0xffa8831a, 0xff5f8a30, 0xff8a6a52, 0xff5f7f98, 0xffb05f85, 0xff4d7a5f }; ///< One of them for any other app, by its name.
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
    virtual int panelWidth() const;
    /** The bar for searching is the top of the page's sheet. Else it lies on the frame, and the sheet moves down whole. */
    virtual bool findsOnSheet() const { return true; }
    /** A failure in a message is told by a mark before it. Else by its colour. */
    virtual bool marksFailures() const { return true; }
    /** Where a dialog opens. `page` is the sheet of the open app, all in the coordinates of the screen. */
    virtual QPoint sheetPosition(const QSize& sheet, const QRect& window, const QRect& page, const QRect& screen) const;

    virtual QFont font(Text text, bool strong = false) const;
    virtual QFont buttonFont(ButtonLook look) const;
    virtual QFont tabFont(bool chosen) const;
    QFont countFont() const;
    int buttonHeight(ButtonLook look) const;
    int buttonPadding(ButtonLook look) const;                   ///< Left and right of what it says.
    virtual double buttonRadius(ButtonLook look) const;
    virtual QStringList fontFiles() const;                      ///< In the resources. Loaded while the theme is active.
    QColor appColour(const Service& service) const;
    virtual IconLook iconLook(bool resting) const;

    // Small shapes. Each paints into the rectangle it is given and changes nothing else on the painter.
    virtual void paintButton(QPainter& painter, const QRectF& rect, ButtonLook look, const ControlState& state) const;
    virtual QColor buttonText(ButtonLook look, const ControlState& state) const;
    /** `position` runs from 0 (off) to 1 (on). */
    virtual void paintSwitch(QPainter& painter, const QRectF& rect, double position, const ControlState& state) const;
    virtual void paintFocus(QPainter& painter, const QRectF& rect, double radius) const;
    virtual QSizeF countSize(const QString& text) const;
    /** A red count. `ring` separates it from the icon below; invalid for none. */
    virtual void paintCount(QPainter& painter, const QRectF& rect, const QString& text, const QColor& ring) const;
    /** The same with "!": something is wrong with an app. */
    virtual void paintTrouble(QPainter& painter, const QRectF& rect, const QColor& ring) const;
    /** An app loads. `icon` is where it stands awake, `run` as in TileMotion. */
    virtual void paintLoading(QPainter& painter, const QRectF& icon, double run) const;
    /** One of the tabs of a dialog, with the word in it. */
    virtual void paintTab(QPainter& painter, const QRectF& rect, const QString& text, const ControlState& state) const;
    /** What the apps of a folder stand on, from the first tile to the last. `chosen`: what is dragged would get into it. */
    void paintFolderGround(QPainter& painter, const QRectF& tiles, bool chosen) const;
    /** One app of the rail or the dock's strip, without the plate behind it: its picture and then its marks. */
    void paintTile(QPainter& painter, const QRectF& rect, const rail::Tile& tile, const ControlState& state, const TileMotion& motion) const;
    virtual void paintTilePicture(QPainter& painter, const QRectF& rect, const rail::Tile& tile, const ControlState& state, const TileMotion& motion) const;
    virtual void paintTileMarks(QPainter& painter, const QRectF& rect, const rail::Tile& tile, const ControlState& state, const TileMotion& motion) const;
    virtual void paintPlate(QPainter& painter, const QRectF& tile, const ControlState& state, const Service* service) const;
    QRectF plateOf(const QRectF& tile) const;                   ///< Where that plate lies. A low tile has a flat one.

    /**
     * What marks the chosen one among several, an app in the rail or a word of a choice, is a clear drop: at rest it lies below
     * the chosen one, and on its way to another over all of them and shows them bent. Else it is a ground behind them that
     * slides, or their ink alone.
     */
    virtual bool hasDrops() const { return false; }
    /** That drop on the frame. `below` draws what it passes over; without it the drop is at rest, and its words or picture are drawn on it. */
    virtual void paintDrop(QPainter&, const QRectF& /*shape*/, double /*radius*/, const DropLook& /*look*/ = {}, const std::function<void(QPainter&)>& /*below*/ = {}) const {}

    /**
     * What is pressed again and again lies on a shelf: one body for a few signs, or a word, that belong together. It floats, so
     * the panel reaches up below the title bar and down below the heading of the settings, and its rows go under the shelves
     * there. Else both end where the rows do.
     */
    virtual bool hasShelves() const { return false; }
    /** `trace`: of the app that all on it is about; invalid for none. `below` draws what lies under it, if that is more than the frame. */
    virtual void paintShelf(QPainter&, const QRectF& /*shape*/, const QColor& /*trace*/ = {}, const std::function<void(QPainter&)>& /*below*/ = {}) const {}
    /** The one that signs from `first` to `last` lie on. In a row, beside a value, it is as high as they are and nothing goes under it. */
    QRectF shelfOf(const QRect& first, const QRect& last, bool inRow = false) const
    {
        const double rim = inRow ? -1 : 3;
        return QRectF(first.united(last)).adjusted(inRow ? 0 : -rim, -rim, inRow ? 0 : rim, rim);
    }
    static constexpr int ShelfSees = 20;                    ///< `below` is asked for so much around it, for the rim shows what comes.
    int panelRise() const { return hasShelves() ? titleBarHeight() : 0; } ///< So far the panel reaches up below the title bar.

    /** The ground of a menu is painted by the theme, which then has none in its style sheet. */
    virtual bool drawsMenus() const { return false; }
    /** `body`: within the room for a shadow. `chosen`: where the mark of the entry is by now, and `share` 0 .. 1 how much there is of it. */
    virtual void paintMenu(QPainter&, const QRectF& /*body*/, const QRectF& /*chosen*/, double /*share*/) const {}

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
    virtual std::unique_ptr<AppPickerView> createAppPicker(QWidget* parent) const;
    virtual std::unique_ptr<AppFormView> createAppForm(QWidget* parent) const;

protected:
    Colours m_colours;          // Set by the constructor of the theme, then never again.
    Measures m_measures;
    Motion m_motion;
    AppColours m_appColours;

    /** The shape of a count, for a mark in other colours. */
    void paintMark(QPainter& painter, const QRectF& rect, const QString& text, const QColor& ground, const QColor& ink, const QColor& ring) const;

private:
    /** Closed, up to four of its apps, two by two; open, a sign. The ground is the list's: it goes on below the apps. */
    void paintFolder(QPainter& painter, const QRectF& rect, const rail::Tile& tile, const ControlState& state, const TileMotion& motion) const;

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

/** To be called for a glass at `area`: something small has changed below it. All that is bent or blurred may show that, so all of it is painted. */
void paintWhole(QWidget& widget, const QPaintEvent& event, const QRect& area);

/** Reads a short message out in a screen reader. Does nothing when none is running. */
void announce(QWidget* source, const QString& text, bool urgent);

} // namespace theme

} // namespace hub
