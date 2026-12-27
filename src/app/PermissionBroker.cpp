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
    }
    return {};
}

} // namespace

QStringList permissionKeys(Permission permission)
{
    switch (permission)
    {
    case Permission::Camera: return { u"camera"_s };
    case Permission::Microphone: return { u"microphone"_s };
    case Permission::CameraAndMicrophone: return { u"camera"_s, u"microphone"_s };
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
    return owned || allowed == keys.size() ? PermissionVerdict::Allow : PermissionVerdict::Ask;
}

PermissionBroker::PermissionBroker(ConfigStore& config, Prompts& prompts, QObject* parent)
    : QObject(parent), m_config(config), m_prompts(prompts)
{
}

void PermissionBroker::request(const Request& request, std::function<void(bool)> answer)
{
    const QString origin = url::originOf(request.origin);
    const QHash<QString, bool> remembered = m_config.config().permissions.value(request.serviceId).value(origin);
    const PermissionVerdict verdict = decidePermission(request.permission, origin, request.owned, remembered);
    if (verdict != PermissionVerdict::Ask || !request.page)
    {
        const bool allow = verdict == PermissionVerdict::Allow;
        if (allow && request.permission != Permission::Notifications) { emit captureGranted(request.serviceId); }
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
    Question question;
    question.title = u"Permission request"_s;
    question.text = u"%1 wants to %2"_s.arg(request.serviceName, describe(request.permission));
    question.detail = request.owned ? u"Requested by %1."_s.arg(origin)
                                    : u"Requested by %1, which is not part of this app's own site."_s.arg(origin);
    if (screen)
    {
        // Qt WebEngine does not say which of the two it is.
        if (request.owned) { question.detail = u"Requested by the page at %1, or by a page inside it."_s.arg(origin); }
        // Sharing needs a fresh yes every time, so there is nothing to remember.
        question.buttons = { u"Share"_s, u"Don't share"_s };
        question.safeButton = 1;
    }
    else
    {
        question.buttons = { u"Allow"_s, u"Block"_s, u"Not now"_s };
        question.safeButton = 2;
        // An app's own site is never asked about, so this is a stranger: a lasting yes takes a decision of its own. A
        // Block always lasts.
        question.checkbox = u"Always allow"_s;
    }

    // Registered first: a question that is refused because too many are open is answered inside ask().
    m_pending.insert(id, { { {}, request.page, std::move(answer) } });
    const QPointer<QMessageBox> box = m_prompts.ask(request.parent, question, this,
        [this, id, request, screen](const Answer& given)
        {
            finish(id, request, given.button == 0, !screen && (given.button == 1 || (given.button == 0 && given.checked)));
        });
    if (!box) { return; }
    if (const auto open = m_pending.find(id); open != m_pending.end()) { open->first().box = box; }
    // The page the question is about is gone: an answer would go to whatever replaced it.
    connect(request.page, &WebView::navigationCommitted, box, &QMessageBox::reject);
    connect(request.page, &WebView::rendererGone, box, &QMessageBox::reject);
    connect(request.page, &QObject::destroyed, box, &QMessageBox::reject);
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
    if (granted) { emit captureGranted(request.serviceId); }
}

void PermissionBroker::forget(const QString& serviceId)
{
    m_questions.forget(serviceId);
    QList<QPointer<QMessageBox>> boxes;
    for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it)
    {
        if (it.key().startsWith(serviceId + u'\n') && !it->isEmpty()) { boxes.append(it->first().box); }
    }
    for (const QPointer<QMessageBox>& box : std::as_const(boxes)) { if (box) { box->reject(); } }
}

} // namespace hub
