/**
 * @file Desktop.h
 * @brief A small Wayland desktop inside the test, in a thread of its own. It shows nothing. It keeps the books of what the
 *        program has with it, and ends the program for the same mistakes as a real one.
 */
#pragma once

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QMargins>
#include <QPoint>
#include <QSize>

#include <functional>
#include <memory>
#include <thread>

struct wl_client;
struct wl_display;
struct wl_event_source;
struct wl_global;
struct wl_resource;

class Desktop
{
public:
    enum class Role { None, Layer, Window, Popup };
    struct Surface
    {
        Role role = Role::None;
        int age = 0;                                        ///< Which role was given out later is above.
        QByteArray name;                                    ///< Of a layer window.
        QByteArray output;                                  ///< The one it was made for.
        uint32_t layer = 0;
        uint32_t anchors = 0;
        uint32_t keys = 0;
        int32_t zone = -1;
        QMargins inset;
        QSize size { 0, 0 };                                ///< Asked for.
        int changes = 0;                                    ///< Of all of this, by how often the program has said something.
        bool picture = false;                               ///< It is on the screen.
        bool overLayer = false;                             ///< A menu of a layer window.
    };

    /** Somebody has asked whether the program that he starts may come to the front. */
    struct Question
    {
        uint32_t serial = 0;                                ///< Of the press that it is about. 0: of none.
        bool seat = false;
        Role role = Role::None;                             ///< Of the window that he names. None: it has closed.
        QSize size;                                         ///< The same.
    };
    enum class Leave { None, Silent, Given, Refused };      ///< Knows nothing of that, or gives no answer, or a word for it, or KWin's word for no.

    /** Before QApplication, which connects to it. */
    Desktop();
    ~Desktop();
    Desktop(const Desktop&) = delete;
    Desktop& operator=(const Desktop&) = delete;

    void addOutput(const QByteArray& name, QPoint at, int scale = 1);
    /** Closes its windows first, like wlroots. */
    void removeOutput(const QByteArray& name);
    /** Another version of wlr-layer-shell for those who ask from now on; 0 is none. */
    void offerLayerShell(int version);
    void offerPlasma(bool yes);
    /** Tells who asks about the windows of other programs. There are two, and one of them may be a film. */
    void offerWindows(bool yes);
    /** For those who ask from now on. */
    void offerLeave(Leave leave);
    QList<Question> questions();
    /** Of the last click. */
    uint32_t pressed();
    /** On that output, or none. A name of no output is a film whose place is not told, as on Sway. */
    void film(const QByteArray& output);
    /** Closes the layer window that was put up last, as KWin does for Alt+F4. */
    void closeTopmost();

    /** Gives the keyboard to the first ordinary window, or takes it away. */
    void activate(bool yes);
    /** Of the mouse, on the window with that role that was made first, or on a later one: from the outside of all windows and back again. */
    void click(QPoint at, Role role = Role::Layer, int which = 0);

    /** What is there with a role, the topmost last. */
    QList<Surface> surfaces();
    QList<Surface> on(Role role);
    /** Everything the program holds on this side, by the name of its interface. */
    QMap<QByteArray, int> objects();

    static constexpr QSize OutputSize { 1920, 1080 };         ///< At a scale of 1.
    static constexpr int PanelHeight = 40;                  ///< At the bottom of each output.

    struct Books;                                           ///< The desktop's own side, only for its thread.

private:
    void onItsThread(const std::function<void()>& what);

    wl_display* m_display = nullptr;
    wl_client* m_client = nullptr;
    int m_wake = -1;                                        ///< Written to when there is something to do on its thread.
    wl_event_source* m_ear = nullptr;
    std::unique_ptr<Books> m_books;
    std::thread m_thread;
};
