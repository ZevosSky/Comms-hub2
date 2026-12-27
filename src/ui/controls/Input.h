/**
 * @file Input.h
 * @brief A line to type in, on its own ground, with a ring while it has the focus or holds something wrong.
 */
#pragma once

#include <QLineEdit>

namespace hub
{

class Input : public QLineEdit
{
    Q_OBJECT

public:
    explicit Input(QWidget* parent);
    void setProblem(bool problem);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    bool m_problem = false;
};

} // namespace hub
