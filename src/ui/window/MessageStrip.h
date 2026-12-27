/**
 * @file MessageStrip.h
 * @brief One message as a line of text with its buttons, for the title bar and the bubble's bar.
 */
#pragma once

#include "ui/Motion.h"
#include "ui/Views.h"
#include "ui/controls/Button.h"

namespace hub
{

class MessageStrip : public QWidget
{
    Q_OBJECT

public:
    explicit MessageStrip(QWidget* parent);
    void setMessage(const std::optional<Message>& message);
    /** True at a button, so that a window can be moved by the rest. */
    bool isButtonAt(QPoint position) const;

signals:
    void accepted();
    void dismissed();

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void place();
    int textWidth() const;

    std::optional<Message> m_message;
    TextButton* m_action;                                   // Children.
    SignButton* m_dismiss;
    Tween* m_shown;                                         ///< Fades the text in.
};

} // namespace hub
