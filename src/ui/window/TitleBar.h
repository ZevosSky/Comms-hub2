/**
 * @file TitleBar.h
 * @brief The default title bar: brand, moving in the page, name of the app, messages, dock mode, window buttons.
 *
 * In a theme with shelves the signs lie on one, which grows when the name comes to stand on it as well, and the button for
 * the dock on another. The panel may scroll below the first.
 */
#pragma once

#include "ui/controls/Fade.h"
#include "ui/controls/Text.h"
#include "ui/window/MessageStrip.h"

#include <QPointer>

namespace hub
{

/** The distances a theme may set, in pixels. As they stand here they are the default's. */
struct TitleBarLook
{
    int signs = 13;                                         ///< From the edge of the rail to the first sign.
    int signGap = 0;
    int name = 12;                                          ///< From the last sign to the name.
    int alone = 12;                                         ///< From the edge of the rail to the name, when there are no signs.
    int message = 12;                                       ///< From the name to a message.
    int dock = 12;                                          ///< Before and behind the button for the dock.
    QPoint nameFrom { 0, 0 };                               ///< From where the name comes while it appears.
};

class TitleBar : public TitleBarView
{
    Q_OBJECT

public:
    TitleBar(const TitleBarLook& look, QWidget* parent);

    void render(const TitleBarState& state) override;
    void showMessage(const std::optional<Message>& message) override;
    void setTextStart(int x) override;
    void setBelow(PanelView* panel) override;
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
    /** Where there is hardly any room, "Home" and "Find in page" go, and then the others. None from under the keyboard. */
    enum class Signs { All, Few, None };
    bool isShown(const SignButton* sign, Signs which) const;
    int nameStart(Signs which) const;                       ///< Behind them.
    QRectF signsShelf() const;                              ///< Of those that are there. Empty: there are none.
    QRectF shelf() const;                                   ///< Of the signs and the name, as wide as it is by now. Empty: there is none.
    bool isOverRows() const;                                ///< Of the panel, scrolled up below it.
    void paintShelves(QPainter& painter, const QPaintEvent& event);

    const TitleBarLook m_look;
    TitleBarState m_state;
    int m_textStart = 0;
    QVector<SignButton*> m_signs;                           // Children, owned by Qt's parent link.
    Label* m_name;
    Fade* m_nameShown;
    Tween* m_shelfEnd;                                      ///< The right edge of that shelf.
    QPointer<PanelView> m_below;
    MessageStrip* m_message;
    TextButton* m_dock;
    Caption* m_minimize;
    Caption* m_maximize;
    Caption* m_close;
};

} // namespace hub
