/**
 * @file NativePage.h
 * @brief A page whose engine draws into a window of its own, as Edge does.
 *
 * Nothing can be painted over such a page, and nothing is painted below it. When it is shown again it has no picture for a few
 * frames, and then one sees what was last painted there. So whoever changes from one page to another has to know when that is over.
 */
#pragma once

#include <QWidget>

namespace hub
{

class NativePage : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;

signals:
    void drawn();                                           ///< Its picture is there, after it was shown. Never comes from a page that hangs.
};

} // namespace hub
