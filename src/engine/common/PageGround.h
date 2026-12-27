/**
 * @file PageGround.h
 * @brief What lies below a page: the shell's colour while the page has drawn nothing, then the white that pages expect.
 *
 * An engine shows white from the moment a page is opened until it draws, which in a dark window is a flash of up to
 * seconds. The same happens for a moment when a window comes back that was minimised or hidden with the page in it.
 * The shell's colour is that of windows in the application's palette.
 */
#pragma once

#include <QColor>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>

namespace hub
{

class PageGround : public QObject
{
public:
    struct Page
    {
        std::function<void(const QColor&)> setGround;
        /** Runs a script that ends with a number. The answer may come late or never, but not once this object is gone. */
        std::function<void(const QString& script, std::function<void(int)> answer)> ask;
    };

    PageGround(Page page, QObject* parent);
    void apply();                                           ///< Once more, for an engine that had no page yet.
    void setCommitted();                                    ///< There is a document now.
    void setEmpty();                                        ///< Nothing gets loaded: who opened the window writes the page, maybe right now.
    void setVisible(bool visible);                          ///< Only a page on screen draws.
    /** Its window went away with the page in it: when it comes back, the engine has to draw the page anew. */
    void setWindowGone();

private:
    void follow();
    void look();

    static constexpr int LookEveryMs = 60;
    static constexpr int MaxLooks = 150;                    ///< A page can stay empty for ever.

    Page m_page;
    QTimer m_timer { this };                                ///< Runs only while a page on screen has drawn nothing yet.
    int m_looks = 0;
    bool m_undrawn = true;                                  ///< The shell's colour lies there.
    bool m_drawnBefore = false;
    bool m_committed = false;
    bool m_visible = false;
    bool m_asking = false;
};

} // namespace hub
