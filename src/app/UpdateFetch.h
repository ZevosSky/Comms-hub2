/**
 * @file UpdateFetch.h
 * @brief Fetches one file of a release, with every limit set: where from, how large, how long. Whether it is genuine others decide.
 */
#pragma once

#include "update/Source.h"

#include <QIODevice>
#include <QObject>
#include <QTimer>

#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace hub
{

/** Only to these addresses may a download lead, however often it is sent on. */
bool isDownloadAddress(const QUrl& url, const update::Source& source);
/**
 * -1: it does not say. When a server has closed the connection behind an answer that sends on, Qt asks once more and then keeps the
 * headers of both: "0, 26485787".
 */
qint64 announcedLength(const QByteArray& header);

class UpdateFetch : public QObject
{
    Q_OBJECT

public:
    enum class End
    {
        Done,
        Missing,                                            ///< The release has no such file.
        Unreachable,                                        ///< The network or the server. Worth another try later.
        NoRoom,
        Refused                                             ///< Too large, or it leads somewhere else.
    };
    struct Limits
    {
        int silenceMs = 60 * 1000;
        int totalMs = 2 * 60 * 60 * 1000;
    };

    explicit UpdateFetch(QObject* parent = nullptr);
    UpdateFetch(QObject* parent, Limits limits);
    ~UpdateFetch() override;

    /**
     * Writes into `into`, which has to stay open and alive until finished() or cancel(). `folder`: on this disk there has to be room for
     * `room` times the file. Empty: not asked.
     */
    void start(const QUrl& address, qint64 maxBytes, QIODevice& into, const update::Source& source, const QString& folder = {}, int room = 1);
    void cancel();                                          ///< finished() does not come any more.
    bool isRunning() const { return m_reply != nullptr; }

signals:
    void finished(hub::UpdateFetch::End end);

private:
    void write();
    void finish(End end);

    Limits m_limits;
    std::unique_ptr<QNetworkAccessManager> m_network;       ///< Exists only during a download. Owns the reply.
    QNetworkReply* m_reply = nullptr;                       ///< Borrowed from m_network.
    QIODevice* m_into = nullptr;
    QString m_folder;
    int m_room = 1;
    qint64 m_maxBytes = 0;
    qint64 m_written = 0;
    qint64 m_length = -1;                                   ///< As announced, or -1.
    QTimer m_total;
};

} // namespace hub
