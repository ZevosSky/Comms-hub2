/**
 * @file PermissionBroker.h
 * @brief Decides web permission requests and asks the user where the rules say so. Port of electron/permissionPolicy.js.
 */
#pragma once

#include "boxes/Box.h"
#include "core/RateLimiter.h"
#include "core/Types.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QWidget>

#include <functional>

namespace hub
{

class ConfigStore;
class Prompts;
class WebView;

enum class PermissionVerdict { Deny, Allow, Ask };

/** Names under which answers are remembered. Empty for permissions that are never remembered. */
QStringList permissionKeys(Permission permission);

/**
 * The rule. `owned`: the asking origin is the app's own site. `remembered`: earlier answers for this app and origin.
 * A remembered Block beats everything. Screen capture always asks. Camera, microphone and what is near the user ask until a yes
 * is remembered, also for the app's own site. Anything not named here is denied.
 */
PermissionVerdict decidePermission(Permission permission, const QString& origin, bool owned, const QHash<QString, bool>& remembered);

class PermissionBroker : public QObject
{
    Q_OBJECT

public:
    struct Request
    {
        QString serviceId;
        QString serviceName;
        QPointer<WebView> page;   ///< The question is withdrawn when this page navigates or goes away.
        QPointer<QWidget> parent;
        QUrl origin;
        bool owned = false;
        bool onScreen = false;    ///< Only a page the user is looking at may open a question.
        Permission permission = Permission::ClipboardRead;
    };

    PermissionBroker(ConfigStore& config, Prompts& prompts, QObject* parent = nullptr);

    /** Answers now or after a question; `answer` never runs once the page is gone. */
    void request(const Request& request, std::function<void(bool)> answer);
    /** For WebViewDelegate::screenAsker(): the same rules, but the question is another's. */
    QString screenAsker(const Request& request);
    void forget(const QString& serviceId);

signals:
    void captureGranted(const QString& serviceId); ///< Camera, microphone or screen: the app must not be put to sleep.
    void notAsked(const hub::PermissionBroker::Request& request); ///< Refused only because its app is not on screen.

private:
    struct Pending
    {
        QPointer<Box> box;
        QPointer<WebView> page;
        std::function<void(bool)> answer;
    };
    PermissionVerdict judge(const Request& request, const QString& origin) const;
    void finish(const QString& id, const Request& request, bool allow, bool remember);

    ConfigStore& m_config;
    Prompts& m_prompts;
    RateLimiter m_questions { 3, 60000 };
    QHash<QString, QList<Pending>> m_pending; ///< One question per app, origin and permission; repeats share its answer.
};

} // namespace hub
