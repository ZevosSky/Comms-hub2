/**
 * @file Text.h
 * @brief Labels. Always plain text, whatever it holds: no page and no name of an app can put markup into the shell.
 */
#pragma once

#include "ui/Theme.h"

#include <QLabel>

namespace hub
{

/**
 * A text in one of the theme's sizes and colours, in lines of the theme's height. Wraps, or is cut at the end with the
 * whole text as its tooltip. Contents margins count.
 */
class Label : public QLabel
{
    Q_OBJECT

public:
    enum class Fit { Wrap, Cut };

    Label(Text size, QColor Colours::* colour, QWidget* parent, bool strong = false, Fit fit = Fit::Wrap);
    void setPlain(const QString& text);                 ///< Compares first. Use it instead of setText().
    void setColour(QColor Colours::* colour);
    void setStrong(bool strong);
    int baseline() const;                               ///< Of the first line, from the top: to line up texts of two sizes.

    bool hasHeightForWidth() const override { return m_fit == Fit::Wrap; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void showCut();

    Text m_size;
    QColor Colours::* m_colour;
    Fit m_fit;
};

/** An app's icon at a fixed size. Draws from the shared pixmap cache and keeps no picture itself. */
class AppPicture : public QWidget
{
    Q_OBJECT

public:
    AppPicture(int side, QWidget* parent);
    void setService(const Service& service, bool resting = false);
    QSize sizeHint() const override { return { m_side, m_side }; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Service m_service;
    int m_side;
    bool m_resting = false;
};

} // namespace hub
