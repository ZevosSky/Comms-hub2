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

/** How long an interrupted download may take to pick itself up before it counts as failed. */
constexpr int InterruptedGraceMs = 10000;

COREWEBVIEW2_DOWNLOAD_STATE stateOf(const ComPtr<ICoreWebView2DownloadOperation>& operation)
{
    return readValue(operation.get(), &ICoreWebView2DownloadOperation::get_State, COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED);
}

} // namespace

void DownloadList::follow(ComPtr<ICoreWebView2DownloadOperation> operation, const QString& path)
{
    auto item = std::make_unique<Item>();
    const quint64 id = ++m_lastId;
    item->id = id;
    item->operation = std::move(operation);
    item->path = path;
    item->grace.setSingleShot(true);
    item->grace.setInterval(InterruptedGraceMs);
    connect(&item->grace, &QTimer::timeout, this, [this, id] { finish(id, false); });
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
        item->grace.stop();
        break;
    case COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED:
        if (!readFlag(item->operation.get(), &ICoreWebView2DownloadOperation::get_CanResume)) { finish(id, false); }
        else if (!item->grace.isActive()) { item->grace.start(); }
        break;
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
    if (!ok) { item->operation->Cancel(); } // Removes the partial file.
    const QString path = item->path;
    QMetaObject::invokeMethod(this, [this, item = std::move(item), path, ok] { emit finished(path, ok); },
                              Qt::QueuedConnection);
}

} // namespace hub::webview2
