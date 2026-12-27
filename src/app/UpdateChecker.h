/**
 * @file UpdateChecker.h
 * @brief Asks GitHub for the latest release. Never downloads or runs anything: it only offers the release page.
 */
#pragma once

#include "ui/HubUi.h"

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
    QUrl page; ///< Empty unless isReleasePage().
};
ReleaseAnswer readRelease(const QByteArray& json, const QString& currentVersion);

class UpdateChecker : public QObject
{
    Q_OBJECT

public:
    static constexpr qint64 MaxReplyBytes = 1024 * 1024;

    /** `endpoint` is replaced in tests. Only https is ever used, for it and for redirects, which must stay on its host. */
    explicit UpdateChecker(QObject* parent = nullptr, const QUrl& endpoint = {});
    ~UpdateChecker() override;

    void check(); ///< Does nothing while a check runs.
    const UpdateInfo& info() const { return m_info; }
    QUrl releasePage() const { return m_page; }

signals:
    void changed();

private:
    void finish(const ReleaseAnswer& answer);
    void fail(const QString& message);
    void read();

    QUrl m_endpoint;
    UpdateInfo m_info;
    QUrl m_page;
    std::unique_ptr<QNetworkAccessManager> m_network; ///< Exists only during a check. Owns the reply.
    QNetworkReply* m_reply = nullptr;                 ///< Borrowed from m_network; null when no check runs.
};

} // namespace hub
