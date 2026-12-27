/**
 * @file Button.h
 * @brief The buttons of the shell: a word on a small ground, and a sign.
 *
 * They take the keyboard's focus with Tab but not with the mouse: a click on the shell never takes it from the page, and a
 * focus ring always means "keyboard". Every setter compares first. The theme paints them.
 */
#pragma once

#include "ui/Icons.h"
#include "ui/Theme.h"

#include <QPushButton>

namespace hub
{

/** What all of them share. Also the base of rows that are pressed as a whole. */
class ShellButton : public QPushButton
{
    Q_OBJECT

public:
    explicit ShellButton(QWidget* parent);

    /** For a command that takes its own row away: the second click of a double click is not one, nor is a held Enter. */
    void setOnce(bool once) { m_once = once; }
    void setTexts(const QString& accessibleName, const QString& toolTip);

protected:
    ControlState controlState() const;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    bool m_once = false;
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
    void setLook(ButtonLook look) { m_look = look; }    ///< Sign (the usual one) or Command.

    QSize sizeHint() const override { return m_size; }
    QSize minimumSizeHint() const override { return m_size; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Glyph m_glyph;
    QSize m_size;
    int m_glyphSide;
    ButtonLook m_look = ButtonLook::Sign;
    bool m_chosen = false;
};

} // namespace hub
