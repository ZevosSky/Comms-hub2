/**
 * @file WebView2Downloads.cpp
 * @brief Download states to a single outcome. Port of the tracking half of electron/downloads.js.
 */
#include "engine/webview2/WebView2Downloads.h"

#include <algorithm>

namespace hub::webview2
{

namespace
{

/** How long a download whose line was cut may stand still. Wi-Fi takes its time after the lid was opened. */
constexpr int PatienceMs = 60000;
constexpr int AgainMs = 5000;

COREWEBVIEW2_DOWNLOAD_STATE stateOf(const ComPtr<ICoreWebView2DownloadOperation>& operation)
{
    return readValue(operation.get(), &ICoreWebView2DownloadOperation::get_State, COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED);
}

DownloadProblem problemOf(const ComPtr<ICoreWebView2DownloadOperation>& operation)
{
    switch (readValue(operation.get(), &ICoreWebView2DownloadOperation::get_InterruptReason, COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_NONE))
    {
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_NO_SPACE: return DownloadProblem::DiskFull;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_FAILED:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED: return DownloadProblem::NotWritable;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_NETWORK_FAILED:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_NETWORK_TIMEOUT:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_NETWORK_DISCONNECTED:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_NETWORK_SERVER_DOWN:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_SERVER_CONTENT_LENGTH_MISMATCH: return DownloadProblem::ConnectionLost;
    default: return DownloadProblem::Unknown;
    }
}

} // namespace

void DownloadList::follow(ComPtr<ICoreWebView2DownloadOperation> operation, const QString& path)
{
    auto item = std::make_unique<Item>();
    const quint64 id = ++m_lastId;
    item->id = id;
    item->operation = std::move(operation);
    item->path = path;
    item->again.setSingleShot(true);
    item->again.setInterval(AgainMs);
    // Trying again may fail without a new state, so that is looked at in any case.
    connect(&item->again, &QTimer::timeout, this, [this, id]
    {
        if (Item* const due = find(id)) { due->operation->Resume(); review(id); }
    });
    // Looked at after the event has returned, because giving up cancels the very operation that is reporting.
    const auto reviewLater = [this, id]
    { QMetaObject::invokeMethod(this, [this, id] { review(id); }, Qt::QueuedConnection); };
    item->events.add<&ICoreWebView2DownloadOperation::add_StateChanged, &ICoreWebView2DownloadOperation::remove_StateChanged>(
        item->operation, m_scope, [reviewLater](ICoreWebView2DownloadOperation*, IUnknown*) { reviewLater(); });
    m_items.push_back(std::move(item));
    reviewLater(); // A small file can be complete by now, and then no event would ever say so.
}

void DownloadList::releaseAll()
{
    m_scope.cancel();
    const auto items = std::exchange(m_items, {});
    for (const auto& item : items)
    {
        item->events.clear();
        if (stateOf(item->operation) == COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED) { item->operation->Cancel(); }
    }
}

DownloadList::Item* DownloadList::find(quint64 id) const
{
    const auto found = std::ranges::find_if(m_items, [id](const auto& item) { return item->id == id; });
    return found == m_items.end() ? nullptr : found->get();
}

void DownloadList::review(quint64 id)
{
    Item* const item = find(id);
    if (!item) { return; }
    switch (stateOf(item->operation))
    {
    case COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED:
        finish(id, true);
        break;
    case COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS:
        item->again.stop();
        break;
    case COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED:
    {
        const INT64 received = readValue(item->operation.get(), &ICoreWebView2DownloadOperation::get_BytesReceived, INT64 { 0 });
        if (received > item->reached)
        {
            item->reached = received;
            item->patience.setRemainingTime(PatienceMs);
        }
        // A full disk or a locked folder is not worth waiting for.
        if (item->patience.hasExpired() || problemOf(item->operation) != DownloadProblem::ConnectionLost
            || !readFlag(item->operation.get(), &ICoreWebView2DownloadOperation::get_CanResume))
        {
            finish(id, false);
        }
        else if (!item->again.isActive()) { item->again.start(); }
        break;
    }
    }
}

void DownloadList::finish(quint64 id, bool ok)
{
    const auto found = std::ranges::find_if(m_items, [id](const auto& item) { return item->id == id; });
    if (found == m_items.end()) { return; }
    // Not destroyed here: this may be the timeout of the item's own timer.
    std::shared_ptr<Item> item = std::move(*found);
    m_items.erase(found);
    item->events.clear();
    const DownloadProblem problem = problemOf(item->operation); // Before cancelling, which is a reason of its own.
    if (!ok) { item->operation->Cancel(); } // Removes the partial file.
    const QString path = item->path;
    QMetaObject::invokeMethod(this, [this, item = std::move(item), path, ok, problem] { emit finished(path, ok, problem); },
                              Qt::QueuedConnection);
}

} // namespace hub::webview2
