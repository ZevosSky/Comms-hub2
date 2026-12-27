/**
 * @file Soft.cpp
 * @brief "Soft", the default theme: one warm ground carries title bar, rail and panel, and the page is a sheet laid in.
 *
 * What runs or can be switched stands on a lighter ground, the open app on a darker one, resting apps on the frame. No
 * outlines, no shadows, no lines between rows. Its shapes and views are the shared defaults of Theme.
 */
#include "ui/themes/Themes.h"

namespace hub
{

namespace
{

Colours softColours(bool dark)
{
    if (!dark)
    {
        const QColor ink(0x27, 0x23, 0x20);
        return { .frame = 0xeeeae7, .group = 0xfaf8f6, .chosen = 0xdfd9d4, .field = 0xeae5e1, .ink = ink, .quiet = 0x5e564f, .onInk = 0xfaf8f6,
                 .key = theme::withAlpha(ink, .08), .keyOver = theme::withAlpha(ink, .14), .keyDown = theme::withAlpha(ink, .2), .over = theme::withAlpha(ink, .05),
                 .off = 0xd9d2cc, .offKnob = 0x7d746c, .red = 0xc62a33, .onRed = Qt::white, .bad = 0xa81f28, .shade = theme::withAlpha(ink, .38), .closeOver = 0xc42b1c };
    }
    const QColor ink(0xf3, 0xee, 0xea);
    return { .frame = 0x2a2624, .group = 0x38332f, .chosen = 0x4d4642, .field = 0x26221f, .ink = ink, .quiet = 0xcac2ba, .onInk = 0x2a2624,
             .key = theme::withAlpha(ink, .1), .keyOver = theme::withAlpha(ink, .17), .keyDown = theme::withAlpha(ink, .24), .over = theme::withAlpha(ink, .05),
             .off = 0x524a45, .offKnob = 0xb3aaa2, .red = 0xc6353b, .onRed = Qt::white, .bad = 0xffaeaa, .shade = QColor(12, 10, 9, 153), .closeOver = 0xc42b1c };
}

class SoftTheme : public Theme
{
public:
    explicit SoftTheme(const Setting& setting) : Theme(setting) { m_colours = softColours(setting.dark); }
};

} // namespace

std::unique_ptr<Theme> createSoftTheme(const Theme::Setting& setting)
{
    return std::make_unique<SoftTheme>(setting);
}

} // namespace hub
