/**
 * @file BubbleBar.h
 * @brief The default row above the page in the dock's bubble.
 */
#pragma once

#include "ui/controls/Rows.h"
#include "ui/controls/Text.h"
#include "ui/window/MessageStrip.h"

namespace hub
{

/** What a theme may set, in pixels. As it stands here it is the default's. */
struct BubbleBarLook
{
    int picture = 20;
    int left = 10;
    int right = 4;
    int gap = 10;                                           ///< Between picture, name and signs.
    int signGap = 0;
    int zoom = 134;                                         ///< Width of the figure with its two buttons, or more if it needs that.
    int message = 14;                                       ///< On both sides of a message.
    /** The two ways out are commands, a word each while there is room. */
    bool words = false;
};

class BubbleBar : public BubbleBarView
{
    Q_OBJECT

public:
    BubbleBar(const BubbleBarLook& look, QWidget* parent);
    void render(const BubbleBarState& state) override;
    void showMessage(const std::optional<Message>& message) override;

protected:
    bool event(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    void makeRoom();
    /** With so much for the name and the message. Otherwise it is the same whichever app is open. */
    int widthNeeded(int name, int message, bool words, bool zoom) const;

    const BubbleBarLook m_look;
    AppPicture* m_picture;                                  // Children, owned by Qt's parent link.
    Label* m_name;
    SignButton* m_back;
    SignButton* m_reload;
    StepperRow* m_zoom;
    MessageStrip* m_message;
    QVector<TextButton*> m_words;                           ///< Collapse and full window, if they are words.
    bool m_speaks = false;                                  ///< There is a message.
};

} // namespace hub
