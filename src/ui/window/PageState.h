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

class PageState : public PageStateView
{
    Q_OBJECT

public:
    explicit PageState(QWidget* parent);
    void render(const PagePlaceholder& content) override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    class Copy;
    void setMargins();

    PagePlaceholder m_content;
    QuietScroll* m_scroll;                                  // Children, owned by Qt's parent link.
    QBoxLayout* m_row;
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

/** Something runs, nobody knows how long. Its timer runs only while it is on screen. */
class ProgressLine : public QWidget
{
    Q_OBJECT

public:
    explicit ProgressLine(QWidget* parent);
    void setColour(const QColor& colour);

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QVariantAnimation* m_run;                               // A child.
    QColor m_colour;
};

} // namespace hub
