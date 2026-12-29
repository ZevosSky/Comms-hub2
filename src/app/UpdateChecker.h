/**
 * @file UpdateChecker.h
 * @brief Asks GitHub for the latest release. No more than that: see Updater.h for what becomes of the answer.
 */
#pragma once

#include "ui/HubUi.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QUrl>

#include <memory>

namespace hub
{

/** 1 when `left` is newer, -1 when older, 0 when equal. "v1.2.0-beta" reads as 1.2.0; missing parts count as 0. */
int compareVersions(const QString& left, const QString& right);

/** https://github.com/ZevosSky/Comms-hub2/releases/... and nothing else: no port, user, or path tricks. */
bool isReleasePage(const QUrl& url);

struct ReleaseAnswer
{
    UpdateInfo info;
    QUrl page;                                        ///< Empty unless isReleasePage().
    QString installable;                              ///< "2.1.0" when the tag is exactly "v2.1.0" and it is a finished release, else empty.
    QDateTime publishedAt;
    QDateTime askedAt;                                ///< By GitHub's clock. The one of this PC may be wrong.
};
ReleaseAnswer readRelease(const QByteArray& json, const QString& currentVersion);

class UpdateChecker : public QObject
{
    Q_OBJECT

public:
    static constexpr qint64 MaxReplyBytes = 1024 * 1024;

    /**
     * `endpoint` is replaced in tests. Only https is ever used, for it and for redirects, which must stay on its host. `isTest`: also
     * http from this PC, see Source.h.
     */
    explicit UpdateChecker(QObject* parent = nullptr, const QUrl& endpoint = {}, bool isTest = false);
    ~UpdateChecker() override;

    void check(); ///< Does nothing while a check runs.
    /**
     * Checks when the last one is `everyMs` old, or a 24th of that if it failed. Not before the first check(). There is no
     * timer for it: whoever notices that the user is back calls this.
     */
    void checkIfDue(qint64 everyMs);
    const UpdateInfo& info() const { return m_answer.info; }
    const ReleaseAnswer& answer() const { return m_answer; }

signals:
    void changed();

private:
    void finish(const ReleaseAnswer& answer);
    void fail(const QString& message);
    void read();

    QUrl m_endpoint;
    bool m_isTest = false;
    ReleaseAnswer m_answer;
    QDateTime m_checkedAt;                            ///< When the last check began. The clock on the wall also counts time asleep.
    std::unique_ptr<QNetworkAccessManager> m_network; ///< Exists only during a check. Owns the reply.
    QNetworkReply* m_reply = nullptr;                 ///< Borrowed from m_network; null when no check runs.
};

} // namespace hub
