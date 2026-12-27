/**
 * @file MessageStrip.h
 * @brief One message with its buttons, for the title bar and the bubble's bar. "!" marks a failure.
 */
#pragma once

#include "ui/Views.h"
#include "ui/controls/Button.h"
#include "ui/controls/Fade.h"

#include <QPixmap>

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
    QRect textRect() const;                                 ///< The room between the mark and the buttons.
    bool isFailure() const;
    QFont face() const;
    int markWidth() const;                                  ///< With the gap behind it; 0 without a mark.

    std::optional<Message> m_message;
    QPixmap m_last;                                         ///< The message that is just going. Its buttons are gone already.
    TextButton* m_action;                                   // Children.
    SignButton* m_dismiss;
    Fade* m_shown;
};

} // namespace hub
