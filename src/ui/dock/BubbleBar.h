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

class BubbleBar : public BubbleBarView
{
    Q_OBJECT

public:
    explicit BubbleBar(QWidget* parent);
    void render(const BubbleBarState& state) override;
    void showMessage(const std::optional<Message>& message) override { m_message->setMessage(message); }

private:
    AppPicture* m_picture;                                  // Children, owned by Qt's parent link.
    Label* m_name;
    SignButton* m_back;
    SignButton* m_reload;
    StepperRow* m_zoom;
    MessageStrip* m_message;
};

} // namespace hub
