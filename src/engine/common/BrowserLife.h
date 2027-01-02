/**
 * @file BrowserLife.h
 * @brief Whether a browser process of ours may be running. Two versions of Edge cannot share the data folder.
 *
 * Edge ends its process some seconds after the last page and starts another one for the next page. So the end of the old one
 * may be reported while there are pages in the new one, or while a page is still being made there.
 */
#pragma once

#include <QtGlobal>

namespace hub
{

/**
 * Begins the line that says that a browser has ended and nobody had told it to. The program opens the pages anew, so this line is all that
 * there is to see of it, and every test with a real Edge looks for it. Two of them have only what the program writes:
 * tests/windows/desktop_test.cpp and tests/stress/tools/stress.py.
 */
inline constexpr char BrowserBroke[] = "Edge's main process ended by itself";

class BrowserLife
{
public:
    void asked() { ++m_onTheirWay; }                        ///< For a page. Exactly one of the next two follows.
    void made(quint32 process)
    {
        --m_onTheirWay;
        m_process = process;
        m_hasPages = true;
    }
    void failed() { --m_onTheirWay; }

    /** True: it was the one with our pages, and they have gone with it. */
    bool ended(quint32 process)
    {
        if (!m_hasPages || process != m_process) { return false; }
        m_hasPages = false;
        return true;
    }

    bool isRunning() const { return m_hasPages || m_onTheirWay > 0; }
    quint32 process() const { return m_process; }

private:
    quint32 m_process = 0;                                  ///< Of the newest page.
    int m_onTheirWay = 0;
    bool m_hasPages = false;                                ///< Or had some, and has not ended yet.
};

} // namespace hub
