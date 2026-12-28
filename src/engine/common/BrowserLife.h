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

private:
    quint32 m_process = 0;                                  ///< Of the newest page.
    int m_onTheirWay = 0;
    bool m_hasPages = false;                                ///< Or had some, and has not ended yet.
};

} // namespace hub
