/**
 * @file LayerShell.h
 * @brief Puts a window into a corner of a Wayland screen, above other windows, through wlr-layer-shell. Also: how a program that we
 *        start may come to the front there.
 *
 * What the program and its module libdocklayer.so agree on, made of public Qt types only. The code behind it needs Qt's own
 * Wayland headers and so fits one version of Qt. That is why it is a module, and why the module asks who is loading it.
 */
#pragma once

#include <QMargins>
#include <QPointer>
#include <QScreen>
#include <QSize>
#include <QWindow>

#include <functional>

namespace hub::layer
{

enum class Keys { Never = 0, Always = 1, OnClick = 2 };     ///< The numbers of the protocol.
enum class Layer { Bottom = 1, Top = 2, Overlay = 3 };      ///< Below other windows, above them, above full-screen ones too.

struct Place
{
    QPointer<QScreen> screen;
    Qt::Edges corner = Qt::RightEdge | Qt::BottomEdge;
    QMargins inset;                                         ///< Distance from the corner's edges. The desktop's panels are already taken off.
    Keys keys = Keys::Never;
    Layer layer = Layer::Top;
    bool besidePanels = true;                               ///< False: the inset counts from the edge of the screen.
    bool operator==(const Place&) const = default;
};

class Shell
{
public:
    virtual ~Shell() = default;
    /** Whether this desktop knows the protocol, and in a version that can hand the keyboard to and fro. Without it nothing
     *  else here may be called, except givesKeysAtOnce(). */
    virtual bool available() const = 0;
    /** Whether a window gets the keyboard at the moment it says OnClick, as with KWin. Elsewhere it takes the click. */
    virtual bool givesKeysAtOnce() const = 0;
    /** Before the window is shown for the first time, and for every change. Another screen or corner needs hide() and show(). */
    virtual void place(QWindow& window, const Place& place) = 0;
    /** Another size for a window that is shown. It takes it when the desktop agrees, so that size and place change together. */
    virtual void resize(QWindow& window, const QSize& size) = 0;
    /** Takes a shown window from the screen and shows it in its place as the topmost, without the window noticing: a dialog
     *  that is hidden would give its answer. */
    virtual void putUpAgain(QWindow& window) = 0;
    /** The window is an ordinary one the next time it is shown. */
    virtual void release(QWindow& window) = 0;
    /** What panels leave free on the screen. Answers later: with an empty size if the desktop does not say, and not at all
     *  when the screen or this object goes first. */
    virtual void askRoom(QScreen& screen, std::function<void(QSize)> answer) = 0;
    /** Tells whether a full-screen window is on this screen, first what is there and then each change, until it is called again;
     *  null ends it. Never in the middle of a call. False where the desktop does not say. */
    virtual bool watchFilm(QScreen* screen, std::function<void(bool)> tell) = 0;
    /** The desktop took the window away, usually with its screen. It is shown again only after hide() or putUpAgain(). */
    std::function<void(QWindow*)> dismissed;
    /** A press into any window, also into one that has a question above it. Qt tells nobody of that one, but the desktop may
     *  have put the window in front of its question. */
    std::function<void(QWindow*)> pressed;
};

/** Null if the module was built with another Qt or for another version of this header: classes of the same name could have another
 *  shape. The caller owns the result, and destroys it before QApplication. */
using CreateShell = Shell* (*)(const char* qtVersion, const char* thisHeader);
inline constexpr char CreateShellName[] = "commsHubLayerShell";

/** Asks the desktop for leave to come to the front, for a program that the user's last press starts. `ours`: the window that asks if
 *  the pressed one has closed. The answer comes later and once, and is empty when the desktop says no or takes too long; none comes when
 *  the program ends first. False, and no answer: this desktop knows no such thing, or the module does not fit. Needs no layer shell. */
using AskStartToken = bool (*)(const char* qtVersion, const char* thisHeader, const QWindow* ours, std::function<void(const QString&)>&& answer);
inline constexpr char AskStartTokenName[] = "commsHubStartToken";

} // namespace hub::layer
