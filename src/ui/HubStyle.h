/**
 * @file HubStyle.h
 * @brief What a style sheet can't say about the windows, buttons and tabs that Qt draws: menus, tooltips, boxes.
 *
 * Fusion underneath, because the native styles follow neither a palette nor a style sheet consistently. ThemeHost makes
 * one and gives it to the application. It asks for the active theme while it draws, so it outlives a change of the look.
 */
#pragma once

#include <QProxyStyle>

namespace hub
{

class HubStyle : public QProxyStyle
{
    Q_OBJECT

public:
    HubStyle();

    using QProxyStyle::polish;
    void polish(QWidget* widget) override;
    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override;
    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override;
    QSize sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& size, const QWidget* widget) const override;
    int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override;
    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* answer) const override;

private:
    QObject* m_popups;                                      ///< A child. Watches menus and tooltips.
};

} // namespace hub
