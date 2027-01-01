/**
 * @file UpdateFetch.cpp
 * @brief See UpdateFetch.h.
 */
#include "app/UpdateFetch.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStorageInfo>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int MaxRedirects = 3;                             // GitHub needs one.
constexpr qint64 BufferBytes = 1024 * 1024;                 // More than this is not read from the network before it is written.

} // namespace

bool isDownloadAddress(const QUrl& url, const update::Source& source)
{
    if (!url.isValid() || !url.userInfo().isEmpty()) { return false; }
    const bool isTest = source.isTest && url.scheme() == "http"_L1 && url.host() == "127.0.0.1"_L1;
    if (!isTest && (url.scheme() != "https"_L1 || url.port() != -1)) { return false; }
    const QString host = url.host();
    return std::ranges::any_of(source.hosts, [&](const QString& allowed)
    {
        return allowed.startsWith("*."_L1) ? host.endsWith(QStringView(allowed).sliced(1)) && host.size() >= allowed.size() : host == allowed;
    });
}

qint64 announcedLength(const QByteArray& header)
{
    bool isNumber = false;
    const qint64 length = header.sliced(header.lastIndexOf(',') + 1).trimmed().toLongLong(&isNumber);
    return isNumber && length >= 0 ? length : -1;
}

UpdateFetch::UpdateFetch(QObject* parent)
    : UpdateFetch(parent, Limits())
{
}

UpdateFetch::UpdateFetch(QObject* parent, Limits limits)
    : QObject(parent), m_limits(limits)
{
    m_total.setSingleShot(true);
    connect(&m_total, &QTimer::timeout, this, [this]() { finish(End::Unreachable); });
}

UpdateFetch::~UpdateFetch()
{
    cancel();
}

void UpdateFetch::cancel()
{
    m_total.stop();
    if (!m_reply) { return; }
    m_reply->disconnect(this);
    m_reply = nullptr;
    m_into = nullptr;
    m_network.release()->deleteLater();                     // This may run inside a signal of the reply.
}

void UpdateFetch::finish(End end)
{
    cancel();
    emit finished(end);
}

void UpdateFetch::start(const QUrl& address, qint64 maxBytes, QIODevice& into, const update::Source& source, const QString& folder, int room)
{
    cancel();
    m_into = &into;
    m_folder = folder;
    m_room = room;
    m_maxBytes = maxBytes;
    m_written = 0;
    m_length = -1;
    m_network = std::make_unique<QNetworkAccessManager>();
    QNetworkRequest request(address);
    request.setRawHeader("User-Agent", "Comms-Hub-Updater");
    request.setRawHeader("Accept-Encoding", "identity");    // Or the number of bytes would not be that of the file.
    request.setTransferTimeout(m_limits.silenceMs);
    request.setMaximumRedirectsAllowed(MaxRedirects);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    m_reply = m_network->get(request);
    m_reply->setReadBufferSize(BufferBytes);
    m_total.start(m_limits.totalMs);

    connect(m_reply, &QNetworkReply::redirected, this, [this, source](const QUrl& target)
    {
        if (isDownloadAddress(target, source)) { emit m_reply->redirectAllowed(); }
        else { finish(End::Refused); }
    });
    connect(m_reply, &QNetworkReply::metaDataChanged, this, [this]()
    {
        if (m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) { return; }
        m_length = announcedLength(m_reply->rawHeader("Content-Length"));
        if (m_length > m_maxBytes) { finish(End::Refused); return; }
        if (!m_folder.isEmpty() && QStorageInfo(m_folder).bytesAvailable() < m_length * m_room) { finish(End::NoRoom); }
    });
    connect(m_reply, &QNetworkReply::readyRead, this, &UpdateFetch::write);
    connect(m_reply, &QNetworkReply::finished, this, [this]()
    {
        const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 404) { finish(End::Missing); return; }
        if (m_reply->error() != QNetworkReply::NoError || status != 200) { finish(End::Unreachable); return; }
        write();
        // To Qt an answer that breaks off in the middle is a whole one. It must not look like a file that somebody has altered.
        if (m_reply) { finish(m_length < 0 || m_written == m_length ? End::Done : End::Unreachable); }
    });
}

void UpdateFetch::write()
{
    if (m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) { return; } // The page of an error.
    while (m_reply->bytesAvailable() > 0)
    {
        const QByteArray part = m_reply->read(BufferBytes);
        m_written += part.size();
        if (m_written > m_maxBytes) { finish(End::Refused); return; }
        if (m_into->write(part) != part.size()) { finish(End::NoRoom); return; }
    }
}

} // namespace hub
