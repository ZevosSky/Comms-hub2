/**
 * @file UpdateChecker.cpp
 * @brief One small https request with every limit set.
 */
#include "app/UpdateChecker.h"

#include "core/Version.h"
#include "update/Source.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimeZone>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int TimeoutMs = 20000;

/** The leading "1.2.3" of a tag, or empty. */
QString versionOf(const QString& tag)
{
    static const QRegularExpression pattern(u"^v?(\\d{1,6}(?:\\.\\d{1,6}){0,3})(?:[-+].*)?$"_s, QRegularExpression::CaseInsensitiveOption);
    return pattern.match(tag.trimmed()).captured(1);
}

QDateTime readHttpDate(const QByteArray& text)
{
    QDateTime date = QLocale::c().toDateTime(QString::fromLatin1(text), u"ddd, dd MMM yyyy hh:mm:ss 'GMT'"_s);
    date.setTimeZone(QTimeZone::UTC);
    return date;
}

} // namespace

int compareVersions(const QString& left, const QString& right)
{
    const QStringList a = versionOf(left).split(u'.');
    const QStringList b = versionOf(right).split(u'.');
    for (qsizetype i = 0; i < qMax(a.size(), b.size()); ++i)
    {
        const int difference = a.value(i).toInt() - b.value(i).toInt();
        if (difference != 0) { return difference > 0 ? 1 : -1; }
    }
    return 0;
}

bool isReleasePage(const QUrl& url)
{
    if (!url.isValid() || url.scheme() != "https"_L1 || url.host() != "github.com"_L1) { return false; }
    if (url.port() != -1 || !url.userInfo().isEmpty()) { return false; }
    // Compared undecoded: an encoded slash or dot is not a path GitHub makes, so it is refused, not interpreted.
    const QString path = url.path(QUrl::FullyEncoded);
    static const QRegularExpression pattern(u"^/(?i:ZevosSky/Comms-hub2)/releases/[A-Za-z0-9._/+-]+$"_s);
    return pattern.match(path).hasMatch() && !path.contains(".."_L1);
}

ReleaseAnswer readRelease(const QByteArray& json, const QString& currentVersion)
{
    ReleaseAnswer answer;
    const QJsonObject release = QJsonDocument::fromJson(json).object();
    const QString tag = release.value("tag_name"_L1).toString();
    const QString latest = versionOf(tag);
    if (latest.isEmpty())
    {
        answer.info.status = UpdateInfo::Status::Failed;
        answer.info.message = u"The update server sent an answer Comms Hub does not understand."_s;
        return answer;
    }
    const QUrl page(release.value("html_url"_L1).toString(), QUrl::StrictMode);
    if (isReleasePage(page)) { answer.page = page; }
    const bool newer = compareVersions(latest, currentVersion) > 0;
    const bool isFinished = !release.value("draft"_L1).toBool() && !release.value("prerelease"_L1).toBool();
    if (isFinished && tag == u'v' + latest && update::isVersion(latest)) { answer.installable = latest; }
    answer.publishedAt = QDateTime::fromString(release.value("published_at"_L1).toString(), Qt::ISODate);
    answer.info.latestVersion = latest;
    answer.info.status = newer ? UpdateInfo::Status::Available : UpdateInfo::Status::UpToDate;
    return answer;
}

UpdateChecker::UpdateChecker(QObject* parent, const QUrl& endpoint, bool isTest)
    : QObject(parent), m_endpoint(endpoint), m_isTest(isTest)
{
    if (m_endpoint.isEmpty()) { m_endpoint = update::Source::ours().latest; }
}

UpdateChecker::~UpdateChecker()
{
    // Destroying the manager aborts the request; none of its signals may arrive in a half-destroyed object.
    if (m_reply) { m_reply->disconnect(this); }
}

void UpdateChecker::check()
{
    if (m_reply) { return; }
    m_checkedAt = QDateTime::currentDateTimeUtc();
    const bool isLocal = m_isTest && m_endpoint.scheme() == "http"_L1 && m_endpoint.host() == "127.0.0.1"_L1;
    if (m_endpoint.scheme() != "https"_L1 && !isLocal) { fail(u"The update address is not secure."_s); return; }

    m_network = std::make_unique<QNetworkAccessManager>();
    QNetworkRequest request(m_endpoint);
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setRawHeader("User-Agent", "Comms-Hub-Updater");
    request.setTransferTimeout(TimeoutMs);
    request.setMaximumRedirectsAllowed(3);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);

    m_answer.info.status = UpdateInfo::Status::Checking;
    m_answer.info.message.clear();
    m_reply = m_network->get(request);
    connect(m_reply, &QNetworkReply::redirected, this, [this](const QUrl& target)
    {
        if (target.scheme() == m_endpoint.scheme() && target.host() == m_endpoint.host()) { emit m_reply->redirectAllowed(); }
        else { m_reply->abort(); }
    });
    connect(m_reply, &QNetworkReply::readyRead, this, [this]()
    {
        // Counted after decompression, so a small compressed answer cannot unfold into a huge one.
        if (m_reply->bytesAvailable() > MaxReplyBytes) { m_reply->abort(); }
    });
    connect(m_reply, &QNetworkReply::finished, this, &UpdateChecker::read);
    emit changed();
}

void UpdateChecker::checkIfDue(qint64 everyMs)
{
    if (!m_checkedAt.isValid()) { return; }
    const qint64 age = m_checkedAt.msecsTo(QDateTime::currentDateTimeUtc());
    // A clock that was set back says nothing about the age.
    if (age < 0 || age >= (info().status == UpdateInfo::Status::Failed ? everyMs / 24 : everyMs)) { check(); }
}

void UpdateChecker::read()
{
    if (m_reply->error() != QNetworkReply::NoError || m_reply->bytesAvailable() > MaxReplyBytes)
    {
        fail(u"Unable to check for updates right now."_s);
        return;
    }
    ReleaseAnswer answer = readRelease(m_reply->read(MaxReplyBytes), QString::fromLatin1(version()));
    answer.askedAt = readHttpDate(m_reply->rawHeader("Date"));
    finish(answer);
}

void UpdateChecker::fail(const QString& message)
{
    ReleaseAnswer answer;
    answer.info.status = UpdateInfo::Status::Failed;
    answer.info.message = message;
    finish(answer);
}

void UpdateChecker::finish(const ReleaseAnswer& answer)
{
    if (m_reply)
    {
        m_reply->disconnect(this);
        m_reply = nullptr;
        // This runs inside the reply's own signal, so the manager goes once that has returned.
        m_network.release()->deleteLater();
    }
    m_answer = answer;
    emit changed();
}

} // namespace hub
