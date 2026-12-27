/**
 * @file TitleBar.h
 * @brief The default title bar: brand, moving in the page, name of the app, messages, dock mode, window buttons.
 */
#pragma once

#include "ui/controls/Fade.h"
#include "ui/controls/Text.h"
#include "ui/window/MessageStrip.h"

namespace hub
{

class TitleBar : public TitleBarView
{
    Q_OBJECT

public:
    explicit TitleBar(QWidget* parent);

    void render(const TitleBarState& state) override;
    void showMessage(const std::optional<Message>& message) override { m_message->setMessage(message); }
    void setTextStart(int x) override;
    bool isHandle(QPoint position) const override;
    QRect maximizeButton() const override;
    void setMaximizeState(bool over, bool down) override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    class Caption;
    void apply(const TitleBarState& state);
    SignButton* sign(Glyph glyph, const QString& name, const QString& tip, TitleCommand command);
    void place();

    TitleBarState m_state;
    int m_textStart = 0;
    QVector<SignButton*> m_signs;                           // Children, owned by Qt's parent link.
    Label* m_name;
    Fade* m_nameShown;
    MessageStrip* m_message;
    TextButton* m_dock;
    Caption* m_minimize;
    Caption* m_maximize;
    Caption* m_close;
};

} // namespace hub
