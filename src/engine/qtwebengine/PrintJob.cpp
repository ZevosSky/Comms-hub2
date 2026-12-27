/**
 * @file PrintJob.cpp
 * @brief See PrintJob.h.
 */
#include "engine/qtwebengine/PrintJob.h"

#include "boxes/Box.h"
#include "core/UrlPolicy.h"
#include "engine/common/InputHold.h"
#include "engine/qtwebengine/ProfileHost.h"

#include <QApplication>
#include <QPrintDialog>
#include <QPrinter>
#include <QTimer>

#include <algorithm>
#include <chrono>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace hub
{

namespace
{

/** The engine draws each sheet as a picture. Sharp enough for small print, and 35 MB for a sheet of A4 while it is drawn. */
constexpr int SheetDpi = 300;
/** Far longer than a print takes. A page that hangs never hands over its sheets, and must not stay for ever because of that. */
constexpr auto GiveUp = 5min;

/** Names the job in the printer's queue and the file that "Print to file" suggests. The title is the page's own words. */
QString jobName(QString title)
{
    if (title.trimmed().isEmpty()) { return {}; }
    return url::safeFileName(title.replace(u'/', u'-').replace(u'\\', u'-'));
}

} // namespace

PrintJob::PrintJob(LivePage& live, const std::optional<QWebEngineFrame>& frame)
    : m_live(live), m_frame(frame), m_printer(std::make_unique<QPrinter>())
{
    if (m_frame) { m_printer->setOutputFormat(QPrinter::PdfFormat); }
    m_printer->setResolution(SheetDpi);
    m_printer->setDocName(jobName(live.page().title()));
    m_box = new QPrintDialog(m_printer.get(), &live.container());
    m_box->setWindowTitle(u"Print - %1"_s.arg(live.serviceName()));
    new InputHold(*m_box); // Its child.
    connect(m_box, &QDialog::finished, this, [this](int answer)
    {
        m_box->disconnect(this); // A page that goes tells every box again.
        m_box->deleteLater();
        if (answer == QDialog::Accepted) { print(); }
        else { emit finished(); }
    });
    m_box->setWindowModality(Qt::WindowModal);
    m_box->show();
}

PrintJob::~PrintJob()
{
    delete m_box; // Before the printer it is about.
    if (isRunning()) { m_live.profile().printEnded(); }
}

bool PrintJob::isBoxOpen()
{
    return std::ranges::any_of(QApplication::topLevelWidgets(),
                               [](const QWidget* window) { return window->isVisible() && qobject_cast<const QPrintDialog*>(window); });
}

void PrintJob::print()
{
    m_page.emplace(m_live);
    m_live.profile().printStarted();
    QTimer::singleShot(GiveUp, this, [this]
    {
        static_cast<void>(m_printer.release()); // The engine may still be drawing on it, and there is no telling when it ends.
        end(false);
    });
    if (m_printer->outputFormat() == QPrinter::PdfFormat)
    {
        // Straight from the page: letters stay letters, where a printed file would hold pictures of them.
        connect(&m_live.page(), &QWebEnginePage::pdfPrintingFinished, this, [this](const QString&, bool ok) { end(ok); });
        if (m_frame) { m_frame->printToPdf(m_printer->outputFileName()); }
        else { m_live.page().printToPdf(m_printer->outputFileName(), m_printer->pageLayout(), m_printer->pageRanges()); }
        return;
    }
    if (m_frame) { end(false); return; }
    connect(&m_live.view(), &QWebEngineView::printFinished, this, &PrintJob::end);
    m_live.view().print(m_printer.get());
}

void PrintJob::end(bool ok)
{
    disconnect(&m_live.page(), nullptr, this, nullptr);
    disconnect(&m_live.view(), nullptr, this, nullptr);
    if (!ok)
    {
        // The engine's thread says so just before it lets go of the printer.
        QTimer::singleShot(1s, qApp, [printer = std::shared_ptr<QPrinter>(std::move(m_printer))] {});
        if (m_live.delegate())
        {
            const QString advice = m_frame ? u"It is only a part of the page. Choose \"Print to File (PDF)\", then print that file."_s
                : u"For a file, check that its folder can be written to. For a printer, check that it is switched on."_s;
            auto* box = new Box(u"Print - %1"_s.arg(m_live.serviceName()), u"This page could not be printed"_s, advice, { u"OK"_s }, &m_live.container());
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setWindowModality(Qt::WindowModal);
            box->show();
        }
    }
    emit finished();
}

} // namespace hub
