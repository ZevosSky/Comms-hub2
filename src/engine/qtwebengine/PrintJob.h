/**
 * @file PrintJob.h
 * @brief One print: the system's print box, and then the page and the printer until the engine is done with them.
 */
#pragma once

#include "engine/qtwebengine/LivePage.h"

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QWebEngineFrame>

#include <memory>
#include <optional>

class QPrintDialog;
class QPrinter;

namespace hub
{

class PrintJob final : public QObject
{
    Q_OBJECT

public:
    /**
     * A box asks where to print; "Print to file" is one of its printers. Cancelling it ends the job. For a frame it is the
     * only one that works: the engine sends nothing but whole pages to a printer.
     */
    explicit PrintJob(LivePage& live, const std::optional<QWebEngineFrame>& frame = {});
    ~PrintJob() override;

    /** There is one print box in the whole program, whichever page it belongs to. */
    static bool isBoxOpen();

    /** Printing has begun. The page then stays until it is done, also when its window is closed. */
    bool isRunning() const { return m_page.has_value(); }
    bool isHandedOver() const { return m_isHandedOver; } ///< The page's part is done, the rest is the engine's.

    /** The page in the box is no longer there: another one would be printed. */
    void pageReplaced();
    /** Nobody sees the page any more. It gets the time to finish, but not if it hangs. */
    void pageClosed();

signals:
    void finished();

private:
    void print();
    void askPage();
    void end(bool ok);
    void giveUp(bool tell);
    void finish();
    void tellFailure();

    LivePage& m_live;
    std::optional<QWebEngineFrame> m_frame;
    std::unique_ptr<QPrinter> m_printer;
    QPointer<QPrintDialog> m_box;          ///< Belongs to the page's widget, and goes with it.
    std::optional<LivePage::Busy> m_page;  ///< Held while the engine works. Its thread draws on m_printer.
    QTimer m_patience;
    bool m_isHandedOver = false;
    bool m_isClosed = false;
};

} // namespace hub
