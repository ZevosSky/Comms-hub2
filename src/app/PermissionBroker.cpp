/**
 * @file PermissionBroker.cpp
 * @brief Permission rules, the question, and the remembered answers.
 */
#include "app/PermissionBroker.h"

#include "app/MonotonicClock.h"
#include "app/Prompts.h"
#include "core/ConfigStore.h"
#include "core/UrlPolicy.h"
#include "engine/WebView.h"

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int MaxSharedAnswers = 8;

QString describe(Permission permission)
{
    switch (permission)
    {
    case Permission::Camera: return u"use your camera"_s;
    case Permission::Microphone: return u"use your microphone"_s;
    case Permission::CameraAndMicrophone: return u"use your camera and microphone"_s;
    case Permission::ScreenCapture: return u"share your screen"_s;
    case Permission::Notifications: return u"show notifications"_s;
    case Permission::ClipboardRead: return u"read the clipboard"_s;
    case Permission::ThisComputer: return u"talk to programs on this computer"_s;
    case Permission::LocalNetwork: return u"talk to other devices in your network"_s;
    }
    return {};
}

/** What a hostile page would look for. Even the app's own site has to ask. */
bool isNearby(Permission permission)
{
    return permission == Permission::ThisComputer || permission == Permission::LocalNetwork;
}

/** Something that goes on for a while and ends when the app is put to sleep. */
bool isCapture(Permission permission)
{
    return permission != Permission::Notifications && !isNearby(permission);
}

QString asker(const PermissionBroker::Request& request, const QString& origin)
{
    if (!request.owned) { return u"Requested by %1, which is not part of this app's own site."_s.arg(origin); }
    // Qt WebEngine does not say which of the two it is.
    if (request.permission == Permission::ScreenCapture) { return u"Requested by the page at %1, or by a page inside it."_s.arg(origin); }
    return u"Requested by %1."_s.arg(origin);
}

} // namespace

QStringList permissionKeys(Permission permission)
{
    switch (permission)
    {
    case Permission::Camera: return { u"camera"_s };
    case Permission::Microphone: return { u"microphone"_s };
    case Permission::CameraAndMicrophone: return { u"camera"_s, u"microphone"_s };
    case Permission::ThisComputer: return { u"this-computer"_s };
    case Permission::LocalNetwork: return { u"local-network"_s };
    case Permission::ScreenCapture:
    case Permission::Notifications:
    case Permission::ClipboardRead: break;
    }
    return {};
}

PermissionVerdict decidePermission(Permission permission, const QString& origin, bool owned, const QHash<QString, bool>& remembered)
{
    if (origin.isEmpty()) { return PermissionVerdict::Deny; }
    if (permission == Permission::Notifications) { return owned ? PermissionVerdict::Allow : PermissionVerdict::Deny; }
    if (permission == Permission::ScreenCapture) { return PermissionVerdict::Ask; }
    const QStringList keys = permissionKeys(permission);
    if (keys.isEmpty()) { return PermissionVerdict::Deny; }

    int allowed = 0;
    for (const QString& key : keys)
    {
        const auto known = remembered.constFind(key);
        if (known == remembered.constEnd()) { continue; }
        if (!known.value()) { return PermissionVerdict::Deny; }
        ++allowed;
    }
    return allowed == keys.size() ? PermissionVerdict::Allow : PermissionVerdict::Ask;
}

PermissionBroker::PermissionBroker(ConfigStore& config, Prompts& prompts, QObject* parent)
    : QObject(parent), m_config(config), m_prompts(prompts)
{
}

PermissionVerdict PermissionBroker::judge(const Request& request, const QString& origin) const
{
    const QHash<QString, bool> remembered = m_config.config().permissions.value(request.serviceId).value(origin);
    return decidePermission(request.permission, origin, request.owned, remembered);
}

QString PermissionBroker::screenAsker(const Request& request)
{
    const QString origin = url::originOf(request.origin);
    if (judge(request, origin) != PermissionVerdict::Ask || !request.page) { return {}; }
    if (!request.onScreen)
    {
        emit notAsked(request);
        return {};
    }
    return m_questions.take(request.serviceId, monotonicMs()) ? asker(request, origin) : QString();
}

void PermissionBroker::request(const Request& request, std::function<void(bool)> answer)
{
    const QString origin = url::originOf(request.origin);
    const PermissionVerdict verdict = judge(request, origin);
    if (verdict != PermissionVerdict::Ask || !request.page)
    {
        const bool allow = verdict == PermissionVerdict::Allow;
        if (allow && isCapture(request.permission)) { emit captureGranted(request.serviceId); }
        answer(allow);
        return;
    }

    // Not remembered: the page may ask again when it is in front.
    if (!request.onScreen)
    {
        answer(false);
        emit notAsked(request);
        return;
    }

    const QString id = request.serviceId + u'\n' + origin + u'\n' + QString::number(static_cast<int>(request.permission));
    if (const auto open = m_pending.find(id); open != m_pending.end())
    {
        if (open->size() >= MaxSharedAnswers) { answer(false); return; }
        open->append({ {}, request.page, std::move(answer) });
        return;
    }
    if (!m_questions.take(request.serviceId, monotonicMs())) { answer(false); return; }

    const bool screen = request.permission == Permission::ScreenCapture;
    const bool isKept = request.owned && !screen && !isNearby(request.permission); // Nobody wants to be asked before every call.
    Question question;
    question.fromPage = true;
    question.title = u"Permission request"_s;
    question.text = u"%1 wants to %2"_s.arg(request.serviceName, describe(request.permission));
    question.detail = asker(request, origin);
    if (screen)
    {
        // Only Edge gets here, and its own picker comes next. Sharing takes a fresh choice every time, so nothing is remembered.
        question.detail += u" Next you choose which screen or window others see."_s;
        question.buttons = { u"Don't share"_s, u"Choose…"_s };
    }
    else
    {
        question.buttons = { u"Not now"_s, u"Block"_s, u"Allow"_s };
        // For a stranger, and for what is nearby, a lasting yes takes a decision of its own. A Block always lasts.
        if (isKept) { question.detail += u" \"Allow\" and \"Block\" are kept until you press \"Reset\" in the app's settings."_s; }
        else { question.checkbox = u"Always allow"_s; }
        if (isNearby(request.permission)) { question.detail += u" A company's sign-in can need this. If in doubt, choose \"Not now\"."_s; }
    }

    // Registered first: a question that is refused because too many are open is answered inside ask().
    m_pending.insert(id, { { {}, request.page, std::move(answer) } });
    const QPointer<Box> box = m_prompts.ask(request.parent, question, this,
        [this, id, request, screen, isKept](const Answer& given)
        {
            const bool allow = given.button == (screen ? 1 : 2);
            const bool block = !screen && given.button == 1;
            finish(id, request, allow, block || (allow && (isKept || given.checked)));
        });
    if (!box) { return; }
    if (const auto open = m_pending.find(id); open != m_pending.end()) { open->first().box = box; }
    // The page the question is about is gone: an answer would go to whatever replaced it.
    connect(request.page, &WebView::navigationCommitted, box, &Box::reject);
    connect(request.page, &WebView::rendererGone, box, &Box::reject);
    connect(request.page, &QObject::destroyed, box, &Box::reject);
}

void PermissionBroker::finish(const QString& id, const Request& request, bool allow, bool remember)
{
    const QList<Pending> waiting = m_pending.take(id);
    if (remember)
    {
        const QString origin = url::originOf(request.origin);
        const QStringList keys = permissionKeys(request.permission);
        m_config.update([&](HubConfig& config)
        {
            // The app may have been removed while the question was open.
            const auto known = [&](const Service& service) { return service.id == request.serviceId; };
            if (std::none_of(config.services.cbegin(), config.services.cend(), known)) { return; }
            QHash<QString, bool>& answers = config.permissions[request.serviceId][origin];
            for (const QString& key : keys) { answers.insert(key, allow); }
        });
    }
    bool granted = false;
    for (const Pending& one : waiting)
    {
        if (!one.page) { continue; }
        granted = granted || allow;
        one.answer(allow);
    }
    if (granted && isCapture(request.permission)) { emit captureGranted(request.serviceId); }
}

void PermissionBroker::forget(const QString& serviceId)
{
    m_questions.forget(serviceId);
    QList<QPointer<Box>> boxes;
    for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it)
    {
        if (it.key().startsWith(serviceId + u'\n') && !it->isEmpty()) { boxes.append(it->first().box); }
    }
    for (const QPointer<Box>& box : std::as_const(boxes)) { if (box) { box->reject(); } }
}

} // namespace hub
