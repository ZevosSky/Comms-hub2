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
    /** With less room than this it can hardly be read. 0 without a message, when the last one has faded out. */
    int leastWidth() const { return m_least; }
    /** With less than this some of it is cut. The same after it. */
    int wholeWidth() const { return m_whole; }

signals:
    void accepted();
    void dismissed();
    void emptied();                                         ///< The last message has faded out.

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void place();
    int buttonsWidth() const;                               ///< With the gaps before them.
    QRect textRect() const;                                 ///< The room between the mark and the buttons.
    bool isFailure() const;
    QFont face() const;
    int markWidth() const;                                  ///< With the gap behind it; 0 without a mark.

    std::optional<Message> m_message;
    QPixmap m_last;                                         ///< The message that is just going. Its buttons are gone already.
    int m_least = 0;                                        ///< The least width of the present message, or of that one.
    int m_whole = 0;
    TextButton* m_action;                                   // Children.
    SignButton* m_dismiss;
    Fade* m_shown;
};

} // namespace hub
