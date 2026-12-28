/**
 * @file WebView2Downloads.h
 * @brief Follows accepted downloads until they succeed or fail, and reports each one exactly once.
 */
#pragma once

#include "engine/WebView.h"
#include "engine/webview2/ComSupport.h"

#include <QDeadlineTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <memory>
#include <vector>

namespace hub::webview2
{

class DownloadList final : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    ~DownloadList() override { releaseAll(); }

    void follow(ComPtr<ICoreWebView2DownloadOperation> operation, const QString& path);

    /**
     * Stops following. Running downloads finish on their own in the browser process: a link that opened a window only
     * to start a download must not lose it when that window closes. Stalled ones are cancelled, with their partial file.
     */
    void releaseAll();
    void forget() { m_items.clear(); } ///< They have gone with their browser.

signals:
    void finished(const QString& path, bool ok, DownloadProblem problem);

private:
    struct Item
    {
        quint64 id = 0;
        ComPtr<ICoreWebView2DownloadOperation> operation;
        QString path;
        QTimer again;            ///< Runs while the download is interrupted but could still go on.
        QDeadlineTimer patience; ///< Starts over whenever it has got further.
        INT64 reached = -1;
        Subscriptions events;
    };

    Item* find(quint64 id) const;
    void review(quint64 id);
    void finish(quint64 id, bool ok);

    std::vector<std::unique_ptr<Item>> m_items;
    quint64 m_lastId = 0;
};

} // namespace hub::webview2
