/**
 * @file Sheet.h
 * @brief The window of our own dialogs: a sheet without the system's title bar, laid over the upper part of its window.
 *
 * It is a window of its own and not a layer in the main window, because nothing may be drawn over a page and a native page
 * could not be covered anyway. Where the system uses its own title bar for the main window, the sheet does too.
 */
#pragma once

#include <QDialog>

namespace hub
{

class Sheet : public QDialog
{
    Q_OBJECT

public:
    explicit Sheet(QWidget* parent);

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
};

} // namespace hub
