/**
 * @file Button.h
 * @brief The buttons of the shell: a word on a small ground, and a sign.
 *
 * They take the keyboard's focus with Tab but not with the mouse: a click on the shell never takes it from the page, and a
 * focus ring always means "keyboard". Every setter compares first. The theme paints them.
 */
#pragma once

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

    /** The ring of the keyboard's focus lies around the button, with a gap. The parent leaves RingRoom and calls paintRing(). */
    static constexpr int RingRoom = 4;
    void setRingAround() { m_ringAround = true; }
    void paintRing(QPainter& painter) const;            ///< In the parent's coordinates, if the button has the focus.

protected:
    ControlState controlState() const;
    virtual ButtonLook look() const { return ButtonLook::Command; } ///< The ring follows the ground's corners.
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    QRect ring() const { return geometry().adjusted(-RingRoom, -RingRoom, RingRoom, RingRoom); }

    Warmth m_warmth { this };
    bool m_once = false;
    bool m_ringAround = false;
};

/** A word: a command, or the main button of a dialog. */
class TextButton : public ShellButton
{
    Q_OBJECT

public:
    TextButton(const QString& text, ButtonLook look, QWidget* parent);
    void setWord(const QString& text);                  ///< Plain text: an "&" stays one.
    const QString& word() const { return m_word; }
    void setLook(ButtonLook look);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    ButtonLook look() const override { return m_look; }
    void paintEvent(QPaintEvent* event) override;

private:
    QString m_word;
    ButtonLook m_look;
};

/** A sign without a word: it always has a name and a tooltip instead. */
class SignButton : public ShellButton
{
    Q_OBJECT

public:
    SignButton(Glyph glyph, const QString& accessibleName, const QString& toolTip, QWidget* parent, QSize size = { 32, 32 }, int glyphSide = 18);
    void setChosen(bool chosen);
    void setGlyph(Glyph glyph);

    QSize sizeHint() const override { return m_size; }
    QSize minimumSizeHint() const override { return m_size; }

protected:
    ButtonLook look() const override { return ButtonLook::Sign; }
    void paintEvent(QPaintEvent* event) override;

private:
    Glyph m_glyph;
    QSize m_size;
    int m_glyphSide;
    bool m_chosen = false;
};

} // namespace hub
