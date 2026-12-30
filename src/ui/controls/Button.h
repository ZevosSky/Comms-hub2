/**
 * @file Button.h
 * @brief The buttons of the shell: a word on a small ground, and a sign.
 *
 * They take the keyboard's focus with Tab but not with the mouse: a click on the shell never takes it from the page, and a
 * focus ring always means "keyboard". Every setter compares first. The theme paints them.
 */
#pragma once

#include "ui/Accessible.h"
#include "ui/Icons.h"
#include "ui/Motion.h"
#include "ui/Theme.h"

#include <QPushButton>

namespace hub
{

/**
 * How far the ground of a button has come from rest (0) by hovered (1) to pressed (2). A member of the button, which it
 * watches and repaints and must not outlive; the button asks for value() while it paints.
 */
class Warmth : public QObject
{
    Q_OBJECT

public:
    explicit Warmth(QAbstractButton* button);
    double value() const { return m_way ? m_way->value() : 0.0; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void follow();

    QAbstractButton* m_button;                          ///< The owner.
    Tween* m_way = nullptr;                             ///< A child of the button, made when the pointer comes for the first time.
};

/** What all of them share. Also the base of rows that are pressed as a whole. */
class ShellButton : public QPushButton
{
    Q_OBJECT

public:
    explicit ShellButton(QWidget* parent);

    /** For a command that takes its own row away: the second click of a double click is not one, nor is a held Enter. */
    void setOnce(bool once) { m_once = once; }
    void setTexts(const QString& accessibleName, const QString& toolTip);
    /**
     * For a command that has nothing left to do for now. It is disabled, but not while it has the keyboard: until that goes
     * elsewhere it only looks so and takes nothing. Else the next press of the same key would do something else.
     */
    void setUseful(bool useful);
    bool isUseful() const { return isEnabled() && !m_isSpent; }
    /** For those who can't see it. Whoever paints more than a word and a ground says so here, and calls accessible::tell(). */
    virtual accessible::Painted painted() const { return {}; }

    /** The ring of the keyboard's focus lies around the button, with a gap. The parent leaves RingRoom and calls paintRing(). */
    static constexpr int RingRoom = 4;
    void setRingAround() { m_ringAround = true; }
    void paintRing(QPainter& painter) const;            ///< In the parent's coordinates, if the button has the focus.

protected:
    ControlState controlState() const;
    virtual ButtonLook look() const { return ButtonLook::Command; } ///< The ring follows the ground's corners.
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    int ringRoom() const;                               ///< RingRoom, or less where the parent has less.
    QRect ring() const { const int room = ringRoom(); return geometry().adjusted(-room, -room, room, room); }

    Warmth m_warmth { this };
    bool m_once = false;
    bool m_isSpent = false;                             ///< Has the keyboard and nothing left to do.
    bool m_ringAround = false;
};

/** A word: a command, or the main button of a dialog. Where the theme puts signs before commands, `glyph` is that of this one. */
class TextButton : public ShellButton
{
    Q_OBJECT

public:
    TextButton(const QString& text, ButtonLook look, QWidget* parent, Glyph glyph = Glyph::None);
    void setWord(const QString& text);                  ///< Plain text: an "&" stays one.
    void setGlyph(Glyph glyph);
    /** Where there is no room for the word. It needs a tooltip then. `side`: of its sign, in a theme that shows words alone. */
    void setSignOnly(bool signOnly, int side = 0);
    const QString& word() const { return m_word; }
    int widthWithWord() const { return widthOf(true); } ///< Also while it shows none.
    int widthAsSign() const { return widthOf(false); }  ///< The reverse.

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    ButtonLook look() const override { return m_look; }
    void paintEvent(QPaintEvent* event) override;

private:
    int signSide(bool withWord) const;                  ///< 0: there is a word alone.
    int widthOf(bool withWord) const;

    QString m_word;
    ButtonLook m_look;
    Glyph m_glyph;
    bool m_signOnly = false;
    int m_loneSide = 0;
};

/** A sign without a word: it always has a name and a tooltip instead. Its size is the theme's, unless one is given, and grows with the text. */
class SignButton : public ShellButton
{
    Q_OBJECT

public:
    SignButton(Glyph glyph, const QString& accessibleName, const QString& toolTip, QWidget* parent, QSize size = {}, int glyphSide = 0);
    void setChosen(bool chosen);                        ///< Only for a sign that is a switch.
    accessible::Painted painted() const override { return { .isOn = m_chosen }; }
    void setPaired() { m_paired = true; }               ///< It shares a shelf with the one beside it, where the theme has shelves.

    QSize sizeHint() const override { return m_size; }
    QSize minimumSizeHint() const override { return m_size; }

protected:
    ButtonLook look() const override { return m_look; }
    void setLook(ButtonLook look) { m_look = look; }
    void paintEvent(QPaintEvent* event) override;

private:
    ButtonLook m_look = ButtonLook::Sign;
    Glyph m_glyph;
    QSize m_size;
    int m_glyphSide;
    std::optional<bool> m_chosen;                       ///< None: it is no switch.
    bool m_paired = false;
};

} // namespace hub
