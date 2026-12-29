/**
 * @file Sheet.h
 * @brief The window of every dialog and question: a sheet without the system's title bar, laid over the upper part of its
 *        window.
 *
 * It is a window of its own and not a layer in the main window, because nothing may be drawn over a page and a native page
 * could not be covered anyway. Where the system uses its own title bar for the main window, the sheet does too.
 *
 * This folder knows no theme, so the page engine and the application use it as well as the shell: colours come from the
 * palette, everything else from the application's style sheet. Without either it is a plain dialog.
 */
#pragma once

#include <QDialog>

#include <optional>

namespace hub
{

class Sheet : public QDialog
{
    Q_OBJECT
    Q_PROPERTY(int cornerRadius READ cornerRadius WRITE setCornerRadius)
    Q_PROPERTY(bool lit MEMBER m_isLit)                     ///< Light falls on its edge from above, as on glass. Else the line around it is even.

public:
    explicit Sheet(QWidget* parent);

    int cornerRadius() const { return m_cornerRadius; }
    void setCornerRadius(int pixels);
    /**
     * A page asked for it, at a moment of its own choosing. Such a sheet reaches over the edge of the page, where no page
     * can draw one that looks like it, and what is clicked or typed while it comes does not count. See InputHold. Nor does it
     * take the keyboard from another program; where that can't be prevented, it comes when the user is back. See QuietArrival.
     */
    void setAskedByPage();
    bool isAskedByPage() const { return m_askedByPage; }
    /** Whether the system draws a title bar around it. */
    bool isFramed() const { return !(windowFlags() & Qt::FramelessWindowHint); }
    /** On the screen, or waiting for the user to come back. */
    bool isOpen() const { return isVisible() || m_whenBack; }
    void setVisible(bool visible) override;
    void done(int result) override;

signals:
    void arriving();                                        ///< In its place, but not on the screen yet.
    void grown();                                           ///< While it is on the screen: it has got higher.

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;      ///< Its empty ground moves the window: there is no title bar.
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    virtual void moveWithPointer();                         ///< From here on the window system does it.

private:
    void cutCorners();
    bool isAboveDock() const;

    std::optional<QPoint> m_pressedAt;                      ///< On the ground, as long as it is not being moved.
    QMetaObject::Connection m_whenBack;                     ///< While it waits for the user.
    int m_cornerRadius = 0;
    bool m_isLit = false;
    bool m_askedByPage = false;
};

} // namespace hub
