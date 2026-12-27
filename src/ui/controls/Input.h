/**
 * @file Input.h
 * @brief A line to type in, on its own ground, with a ring around it while it has the focus or holds something wrong.
 */
#pragma once

#include <QLineEdit>

namespace hub
{

class Input : public QLineEdit
{
    Q_OBJECT

public:
    static constexpr int Ring = 2;                          ///< The widget is larger than its ground by this on every side.

    /** `height` of the ground at a text size of 100 %. 0: the theme's. `ringInside`: there is no room around the ground. */
    explicit Input(QWidget* parent, int height = 0, bool ringInside = false);
    int room() const { return m_ringInside ? 0 : Ring; }
    void setProblem(bool problem);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    int m_height;
    bool m_ringInside;
    bool m_problem = false;
};

} // namespace hub
