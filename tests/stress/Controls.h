/**
 * @file Controls.h
 * @brief What there is to press on the screen, under names that stay the same from run to run.
 *
 * A name is a path: the window, the part of it and the control itself, for example "main/panel/app.zoom/Zoom in",
 * "main/rail/p3" or "menu/Reload". When several are called the same, all but the first have a number.
 */
#pragma once

#include <QList>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QWidget>

#include <optional>

namespace stress
{

enum class ControlKind { Button, Field, Scroll, Menu, Page, Ground };

struct Control
{
    QString name;
    QPointer<QWidget> widget;
    QRect seen;                                             ///< What is in sight of it, on the screen. See inReach().
    ControlKind kind = ControlKind::Button;
    bool enabled = true;
};

/** Of any widget, also of one that nobody can press. Without a number. */
QString nameOf(const QWidget* widget);
/** "main", "strip", "bubble", "dialog", "box"... The same word for every window of a kind. */
QString windowKind(const QWidget* window);

/** The windows one can see, without tooltips. */
QList<QWidget*> windowsOnScreen();
/** This part of a window without what lies below the taskbar: that is on top of every window but the dock's and a menu, and gets the press. */
QRect inReach(const QWidget& window, const QRect& part);
/** Everything that takes a click. With a menu or a dialog open, what lies below them is left out unless `all`. */
QList<Control> controlsOnScreen(bool all = false);
std::optional<Control> findControl(const QString& name);
/** Every button of the program itself in windows of these kinds, also those one has to scroll to. Without the one that ends it. */
QStringList namesToPress(const QStringList& windowKinds);
/** Turns the panel to that button. */
void scrollTo(const QString& name);
/** Enabled, and not one that has nothing left to do and only keeps the keyboard, see ShellButton::setUseful(). */
bool takesPresses(const QWidget& widget);
/** A button that ends the program. */
bool endsTheProgram(const QString& name);
/** In a page, and not of the program itself. */
bool isOfPage(const QString& name);
/** What lies there, whether or not it can be pressed. Empty: nothing of ours. */
QString nameAt(QPoint point);

} // namespace stress
