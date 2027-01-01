/**
 * @file PrintJob.cpp
 * @brief See PrintJob.h.
 */
#include "engine/qtwebengine/PrintJob.h"

#include "boxes/Box.h"
#include "core/UrlPolicy.h"
#include "boxes/InputHold.h"
#include "engine/qtwebengine/ProfileHost.h"

#include <QApplication>
#include <QPrintDialog>
#include <QPrinter>
#include <QTimer>
#include <QWebEngineScript>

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
/** The same for a page that is closed, and may only be kept by this: with its sheets handed over, and without. */
constexpr auto GiveUpClosed = 1min;
constexpr auto GiveUpHanging = 5s;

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
    m_patience.setSingleShot(true);
    connect(&m_patience, &QTimer::timeout, this, [this] { giveUp(true); });
    connect(&live.page(), &QWebEnginePage::renderProcessTerminated, this, [this]
    {
        // Crashed before its part was done: nothing more comes of it. The app tells of the crash.
        if (!isRunning()) { pageReplaced(); }
        else if (!m_isHandedOver) { giveUp(false); }
    });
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

void PrintJob::pageReplaced()
{
    if (isRunning() || !m_box) { return; }
    for (QDialog* dialog : m_box->findChildren<QDialog*>()) { dialog->reject(); } // The printer's properties.
    if (m_box) { m_box->reject(); }
}

void PrintJob::pageClosed()
{
    m_isClosed = true;
    if (isRunning()) { m_patience.start(m_isHandedOver ? GiveUpClosed : GiveUpHanging); }
}

void PrintJob::print()
{
    if (m_frame && !m_frame->isValid()) { m_frame.reset(); end(false); return; }
    m_page.emplace(m_live);
    m_live.profile().printStarted();
    m_patience.start(GiveUp);
    m_live.setOnPaper(true); // Its window may have been away while the box was open, and the ground is the window's colour since.
    if (m_printer->outputFormat() == QPrinter::PdfFormat)
    {
        // Straight from the page: letters stay letters, where a printed file would hold pictures of them.
        connect(&m_live.page(), &QWebEnginePage::pdfPrintingFinished, this, [this](const QString&, bool ok) { end(ok); });
        if (m_frame) { m_frame->printToPdf(m_printer->outputFileName()); }
        else { m_live.page().printToPdf(m_printer->outputFileName(), m_printer->pageLayout(), m_printer->pageRanges()); }
        askPage();
        return;
    }
    if (m_frame) { end(false); return; }
    connect(&m_live.view(), &QWebEngineView::printFinished, this, &PrintJob::end);
    m_live.view().print(m_printer.get());
    askPage();
}

/** Sent after the order to print. So a page that answers has worked that off, and one that hangs never answers. */
void PrintJob::askPage()
{
    const auto answered = [self = QPointer(this)](const QVariant& answer)
    {
        if (!self || !answer.isValid()) { return; }
        self->m_isHandedOver = true;
        self->m_live.setOnPaper(false);
        if (self->m_isClosed && self->m_patience.isActive()) { self->m_patience.start(GiveUpClosed); }
    };
    QWebEngineFrame frame = m_frame.value_or(m_live.page().mainFrame());
    frame.runJavaScript(u"0"_s, QWebEngineScript::ApplicationWorld, answered);
}

void PrintJob::end(bool ok)
{
    if (!ok)
    {
        // The engine's thread says so just before it lets go of the printer.
        QTimer::singleShot(1s, qApp, [printer = std::shared_ptr<QPrinter>(std::move(m_printer))] {});
        tellFailure();
    }
    finish();
}

void PrintJob::giveUp(bool tell)
{
    // The engine may still be drawing on it, and there is no telling when it ends. A file is written without it.
    if (m_printer->outputFormat() != QPrinter::PdfFormat) { static_cast<void>(m_printer.release()); }
    if (tell) { tellFailure(); }
    finish();
}

void PrintJob::finish()
{
    m_patience.stop();
    m_live.setOnPaper(false);
    disconnect(&m_live.page(), nullptr, this, nullptr);
    disconnect(&m_live.view(), nullptr, this, nullptr);
    emit finished();
}

/** Where its window is closed, another page of the app says it. */
void PrintJob::tellFailure()
{
    const QList<LivePage*>& pages = m_live.profile().pages();
    const auto other = std::ranges::find_if(pages, [](const LivePage* page) { return page->view().isVisible(); });
    const LivePage* const teller = m_live.delegate() ? &m_live : other != pages.end() ? *other : nullptr;
    if (!teller) { return; }
    const QString advice = m_frame ? u"It is only a part of the page. Choose \"Print to File (PDF)\", then print that file."_s
        : u"For a file, check that its folder can be written to. For a printer, check that it is switched on."_s;
    auto* box = new Box(u"Print - %1"_s.arg(m_live.serviceName()), u"This page could not be printed"_s, advice, { u"OK"_s }, &teller->container());
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowModality(Qt::WindowModal);
    box->show();
}

} // namespace hub
