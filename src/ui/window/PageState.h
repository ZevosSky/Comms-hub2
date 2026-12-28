/**
 * @file PageState.h
 * @brief The default picture for "no page here": a heading near the top left, a sentence, buttons, small facts below.
 */
#pragma once

#include "ui/Motion.h"
#include "ui/Views.h"
#include "ui/controls/Button.h"
#include "ui/controls/Scroll.h"
#include "ui/controls/Text.h"

class QBoxLayout;

namespace hub
{

class ProgressLine;

/** What a theme may set, in pixels. As it stands here it is the default's. */
struct PageStateLook
{
    int picture = 44;                                       ///< The app's, beside the heading. 0: none.
    QMargins margins { 40, 44, 32, 24 };                    ///< From the page's edge to the text.
    QMargins narrowMargins { 20, 28, 12, 24 };
    int textWidth = 544;                                    ///< At most.
    QSizeF line { 200, 4 };                                 ///< Of what runs while the app comes.
    double bar = .4;                                        ///< The running part of it.
    int beforeLine = 18;
    ButtonLook second = ButtonLook::Large;                  ///< "Open in browser".
    int buttonGap = 8;
    int facts = 72;                                         ///< Width of their names.
    int factLine = 20;
};

class PageState : public PageStateView
{
    Q_OBJECT

public:
    PageState(const PageStateLook& look, QWidget* parent);
    void render(const PagePlaceholder& content) override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    class Copy;
    void fit();                                             ///< Into the present width.

    const PageStateLook m_look;
    PagePlaceholder m_content;
    QuietScroll* m_scroll;                                  // Children, owned by Qt's parent link.
    QBoxLayout* m_row;
    QBoxLayout* m_buttons;
    AppPicture* m_picture;
    Copy* m_copy;                                           ///< Everything beside the picture. It fades in with a new heading.
    Label* m_title;
    Label* m_body;
    ProgressLine* m_progress;
    TextButton* m_offer;
    TextButton* m_browser;
    QWidget* m_facts;
    Label* m_error;
    Label* m_errorName;
    Label* m_address;
    Label* m_addressName;
};

/** Something runs, nobody knows how long. Its timer runs only while it is on screen and Comms Hub is in use. */
class ProgressLine : public QWidget
{
    Q_OBJECT

public:
    ProgressLine(const PageStateLook& look, QWidget* parent);
    void setColour(const QColor& colour);

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QSizeF m_line;
    double m_bar;
    Beat* m_run;                                            // A child.
    QColor m_colour;
};

} // namespace hub
