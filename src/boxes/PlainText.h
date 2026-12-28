/**
 * @file PlainText.h
 * @brief A paragraph for a box. Always plain text, whatever a page or the name of an app puts into it.
 */
#pragma once

#include <QLabel>

namespace hub
{

/** Wraps at the width it is given, and inside a word that is longer. The theme's style sheet sets its font and lines. */
class PlainText : public QLabel
{
    Q_OBJECT
    Q_PROPERTY(int lineHeight READ lineHeight WRITE setLineHeight)

public:
    /** `role`: WindowText, or PlaceholderText for what is less important. */
    PlainText(const QString& text, QPalette::ColorRole role, QWidget* parent);

    int lineHeight() const;
    void setLineHeight(int pixels);

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    int m_lineHeight = 0;                                   ///< 0: the font's own.
};

} // namespace hub
