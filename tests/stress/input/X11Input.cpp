/**
 * @file X11Input.cpp
 * @brief The XTEST extension of the X server: its events are those of a real mouse and a real keyboard for every program.
 *
 * It has a connection of its own to the server, because Qt's belongs to another thread.
 */
#include "input/Input.h"

#include <QHash>

#include <xcb/xcb.h>
#include <xcb/xtest.h>

#include <cstdlib>

using namespace Qt::StringLiterals;

namespace stress
{

namespace
{

struct Free
{
    void operator()(void* reply) const { std::free(reply); }
};
template <typename T> using Reply = std::unique_ptr<T, Free>;

constexpr xcb_keysym_t ShiftLeft = 0xffe1;

/** What X calls the keys that write nothing. */
xcb_keysym_t symbolOf(int qtKey)
{
    static const QHash<int, xcb_keysym_t> known {
        { Qt::Key_Backspace, 0xff08 }, { Qt::Key_Tab, 0xff09 }, { Qt::Key_Return, 0xff0d }, { Qt::Key_Escape, 0xff1b }, { Qt::Key_Home, 0xff50 },
        { Qt::Key_Left, 0xff51 }, { Qt::Key_Up, 0xff52 }, { Qt::Key_Right, 0xff53 }, { Qt::Key_Down, 0xff54 }, { Qt::Key_PageUp, 0xff55 },
        { Qt::Key_PageDown, 0xff56 }, { Qt::Key_End, 0xff57 }, { Qt::Key_Insert, 0xff63 }, { Qt::Key_Menu, 0xff67 }, { Qt::Key_Enter, 0xff8d },
        { Qt::Key_Delete, 0xffff }, { Qt::Key_Shift, ShiftLeft }, { Qt::Key_Control, 0xffe3 }, { Qt::Key_Alt, 0xffe9 }, { Qt::Key_Meta, 0xffeb } };
    if (qtKey >= Qt::Key_F1 && qtKey <= Qt::Key_F12) { return xcb_keysym_t(0xffbe + (qtKey - Qt::Key_F1)); }
    if (qtKey >= Qt::Key_A && qtKey <= Qt::Key_Z) { return xcb_keysym_t(qtKey - Qt::Key_A + 'a'); }
    if (qtKey >= 0x20 && qtKey <= 0xff) { return xcb_keysym_t(qtKey); }
    return known.value(qtKey, 0);
}

class X11Input final : public Input
{
public:
    X11Input(xcb_connection_t* connection, xcb_window_t root) : m_connection(connection), m_root(root) { readKeys(); }
    ~X11Input() override { xcb_disconnect(m_connection); }

    QString name() const override { return u"XTEST"_s; }
    void move(QPoint to) override { fake(XCB_MOTION_NOTIFY, 0, to); }
    void button(int number, bool down) override { fake(down ? XCB_BUTTON_PRESS : XCB_BUTTON_RELEASE, uint8_t(number)); }

    void wheel(int notches, bool sideways) override
    {
        const uint8_t button = uint8_t((sideways ? 6 : 4) + (notches > 0 ? 0 : 1));
        for (int i = 0; i < std::abs(notches); ++i)
        {
            fake(XCB_BUTTON_PRESS, button);
            fake(XCB_BUTTON_RELEASE, button);
        }
    }

    void key(int qtKey, bool down, bool repeat) override
    {
        const Place place = m_keys.value(symbolOf(qtKey));
        if (repeat || place.code == 0) { return; }          // The server repeats a held key itself.
        const uint8_t shift = m_keys.value(ShiftLeft).code;
        if (qtKey == Qt::Key_Shift) { m_shift = down; }
        const bool lift = place.shifted && !m_shift;
        if (lift && down) { fake(XCB_KEY_PRESS, shift); }
        fake(down ? XCB_KEY_PRESS : XCB_KEY_RELEASE, place.code);
        if (lift && !down) { fake(XCB_KEY_RELEASE, shift); }
    }

    std::optional<QRegion> above(const QWindow& window) const override
    {
        const auto id = xcb_window_t(window.winId());
        const Reply<xcb_translate_coordinates_reply_t> place(xcb_translate_coordinates_reply(m_connection, xcb_translate_coordinates(m_connection, id, m_root, 0, 0), nullptr));
        // The window manager may have put it into a frame.
        xcb_window_t outermost = id;
        for (;;)
        {
            const Reply<xcb_query_tree_reply_t> tree(xcb_query_tree_reply(m_connection, xcb_query_tree(m_connection, outermost), nullptr));
            if (!tree) { return std::nullopt; }
            if (tree->parent == m_root || tree->parent == 0) { break; }
            outermost = tree->parent;
        }
        const Reply<xcb_query_tree_reply_t> all(xcb_query_tree_reply(m_connection, xcb_query_tree(m_connection, m_root), nullptr));
        if (!place || !all) { return std::nullopt; }
        QRegion region;
        const double scale = window.devicePixelRatio();
        const xcb_window_t* const children = xcb_query_tree_children(all.get());
        bool isAbove = false;                               // They come from the lowest to the highest.
        for (int i = 0; i < xcb_query_tree_children_length(all.get()); ++i)
        {
            if (children[i] == outermost) { isAbove = true; continue; }
            if (!isAbove) { continue; }
            const Reply<xcb_get_window_attributes_reply_t> looks(xcb_get_window_attributes_reply(m_connection, xcb_get_window_attributes(m_connection, children[i]), nullptr));
            const Reply<xcb_get_geometry_reply_t> size(xcb_get_geometry_reply(m_connection, xcb_get_geometry(m_connection, children[i]), nullptr));
            if (!looks || !size || looks->map_state != XCB_MAP_STATE_VIEWABLE || looks->_class == XCB_WINDOW_CLASS_INPUT_ONLY) { continue; }
            const int edge = 2 * size->border_width;
            region += QRectF((size->x - place->dst_x) / scale, (size->y - place->dst_y) / scale, (size->width + edge) / scale, (size->height + edge) / scale).toAlignedRect();
        }
        return region;
    }

    std::optional<QPoint> corner(const QWindow& window) const override
    {
        const Reply<xcb_translate_coordinates_reply_t> place(xcb_translate_coordinates_reply(m_connection, xcb_translate_coordinates(m_connection, xcb_window_t(window.winId()), m_root, 0, 0), nullptr));
        return place ? std::optional(QPoint(place->dst_x, place->dst_y)) : std::nullopt;
    }

    QString grabbed() const override
    {
        const Reply<xcb_grab_pointer_reply_t> pointer(xcb_grab_pointer_reply(m_connection,
            xcb_grab_pointer(m_connection, 1, m_root, 0, XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC, XCB_NONE, XCB_NONE, XCB_CURRENT_TIME), nullptr));
        const Reply<xcb_grab_keyboard_reply_t> keyboard(xcb_grab_keyboard_reply(m_connection,
            xcb_grab_keyboard(m_connection, 1, m_root, XCB_CURRENT_TIME, XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC), nullptr));
        xcb_ungrab_keyboard(m_connection, XCB_CURRENT_TIME);
        xcb_ungrab_pointer(m_connection, XCB_CURRENT_TIME);
        xcb_flush(m_connection);
        if (pointer && pointer->status == XCB_GRAB_STATUS_ALREADY_GRABBED) { return u"the pointer"_s; }
        if (keyboard && keyboard->status == XCB_GRAB_STATUS_ALREADY_GRABBED) { return u"the keyboard"_s; }
        return {};
    }

    void finish() override { std::free(xcb_get_input_focus_reply(m_connection, xcb_get_input_focus(m_connection), nullptr)); }

private:
    struct Place
    {
        uint8_t code = 0;
        bool shifted = false;
    };

    void readKeys()
    {
        const xcb_setup_t* setup = xcb_get_setup(m_connection);
        const uint8_t first = setup->min_keycode;
        const uint8_t count = uint8_t(setup->max_keycode - first + 1);
        xcb_get_keyboard_mapping_reply_t* reply = xcb_get_keyboard_mapping_reply(m_connection, xcb_get_keyboard_mapping(m_connection, first, count), nullptr);
        if (!reply) { return; }
        const xcb_keysym_t* symbols = xcb_get_keyboard_mapping_keysyms(reply);
        const int each = reply->keysyms_per_keycode;
        for (int level = 0; level < std::min(each, 2); ++level)
        {
            for (int code = 0; code < count; ++code)
            {
                const xcb_keysym_t symbol = symbols[code * each + level];
                if (symbol != 0 && !m_keys.contains(symbol)) { m_keys.insert(symbol, { uint8_t(first + code), level == 1 }); }
            }
        }
        std::free(reply);
    }

    void fake(uint8_t type, uint8_t detail, QPoint to = {})
    {
        xcb_test_fake_input(m_connection, type, detail, XCB_CURRENT_TIME, m_root, int16_t(to.x()), int16_t(to.y()), 0);
        xcb_flush(m_connection);
    }

    xcb_connection_t* m_connection;
    xcb_window_t m_root;
    QHash<xcb_keysym_t, Place> m_keys;
    bool m_shift = false;
};

} // namespace

std::unique_ptr<Input> Input::ofSystem(QString* problem)
{
    xcb_connection_t* connection = xcb_connect(nullptr, nullptr);
    if (xcb_connection_has_error(connection))
    {
        xcb_disconnect(connection);
        *problem = u"There is no X server to send clicks through."_s;
        return nullptr;
    }
    if (const xcb_query_extension_reply_t* known = xcb_get_extension_data(connection, &xcb_test_id); !known || !known->present)
    {
        xcb_disconnect(connection);
        *problem = u"This X server does not have XTEST."_s;
        return nullptr;
    }
    return std::make_unique<X11Input>(connection, xcb_setup_roots_iterator(xcb_get_setup(connection)).data->root);
}

} // namespace stress
