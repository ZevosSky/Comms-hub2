/**
 * @file ui_preview.h
 * @brief A sample snapshot and a small in-memory application, so the widgets can be tested and drawn without an engine.
 */
#pragma once

#include "core/Folders.h"
#include "core/Programs.h"
#include "ui/Format.h"
#include "ui/Motion.h"
#include "ui/Windows.h"

#include <QStringList>

#include <functional>

namespace preview
{

inline hub::ServiceRow row(const QString& id, const QString& name, const QString& url, const QString& icon, hub::ServiceStatus status)
{
    hub::ServiceRow result;
    result.service.id = id;
    result.service.name = name;
    result.service.url = QUrl(url);
    result.service.icon = icon;
    result.state.status = status;
    result.state.hasView = status != hub::ServiceStatus::Sleeping && status != hub::ServiceStatus::Disabled;
    return result;
}

inline hub::HubSnapshot sample()
{
    using hub::ServiceStatus;
    hub::HubSnapshot snapshot;
    constexpr qint64 mega = 1024 * 1024;
    hub::ServiceRow gmail = row(QStringLiteral("gmail"), QStringLiteral("Gmail"), QStringLiteral("https://mail.google.com/mail/u/0/"),
                                QStringLiteral("builtin:gmail"), ServiceStatus::Active);
    gmail.service.builtIn = true;
    gmail.state.canGoBack = true;
    gmail.badge = 7;
    gmail.memoryBytes = 214 * mega;
    hub::ServiceRow discord = row(QStringLiteral("discord"), QStringLiteral("Discord"), QStringLiteral("https://discord.com/app"),
                                  QStringLiteral("builtin:discord"), ServiceStatus::Protected);
    discord.service.builtIn = true;
    discord.state.protection = hub::Protection::Capture;
    discord.badge = 128;
    discord.memoryBytes = 341 * mega;
    hub::ServiceRow slack = row(QStringLiteral("slack"), QStringLiteral("Slack"), QStringLiteral("https://app.slack.com/client"),
                                QStringLiteral("builtin:slack"), ServiceStatus::Idle);
    slack.service.builtIn = true;
    slack.badge = 3;
    slack.badgeIsAlerts = true;
    slack.memoryBytes = 187 * mega;
    hub::ServiceRow teams = row(QStringLiteral("teams"), QStringLiteral("Teams"), QStringLiteral("https://teams.microsoft.com/v2/"),
                                QStringLiteral("builtin:teams"), ServiceStatus::Sleeping);
    teams.service.builtIn = true;
    hub::ServiceRow wiki = row(QStringLiteral("app-1"), QStringLiteral("Team wiki"), QStringLiteral("http://wiki.example.com/"),
                               QStringLiteral("missing.png"), ServiceStatus::Error);
    wiki.state.error = QStringLiteral("The network connection was lost.");
    hub::ServiceRow calendar = row(QStringLiteral("app-2"), QStringLiteral("Calendar"), QStringLiteral("https://calendar.example.com/"),
                                   QStringLiteral("builtin:globe"), ServiceStatus::Loading);
    hub::ServiceRow messenger = row(QStringLiteral("messenger"), QStringLiteral("Messenger"), QStringLiteral("https://www.facebook.com/messages/"),
                                    QStringLiteral("builtin:messenger"), ServiceStatus::Disabled);
    messenger.service.builtIn = true;
    messenger.service.enabled = false;
    // The hidden app sits between visible ones on purpose: reordering must leave it in its slot.
    snapshot.services = { gmail, discord, messenger, slack, teams, wiki, calendar };
    snapshot.activeId = QStringLiteral("gmail");
    snapshot.settings.activeServiceId = snapshot.activeId;
    snapshot.totalMemoryBytes = 1043 * mega;
    snapshot.shellMemoryBytes = 143 * mega;
    snapshot.update.status = hub::UpdateInfo::Status::UpToDate;
    snapshot.dockSupported = true;
    snapshot.canSlowPages = true;
    snapshot.version = QStringLiteral("2.0.0");
    snapshot.protection.state = hub::DiskProtection::State::Encrypted;
    snapshot.protection.key = hub::DiskProtection::Key::Keyring;
    snapshot.engine = QStringLiteral("Qt WebEngine 6.140 (Chromium 140)");
    return snapshot;
}

/** The apps and figures of the designed pictures, for comparing them with what is drawn here. */
inline hub::HubSnapshot mockup()
{
    using hub::ServiceStatus;
    constexpr qint64 mega = 1024 * 1024;
    hub::HubSnapshot snapshot;
    const auto add = [&](const char* id, const char* name, const char* url, ServiceStatus status, int megabytes, int badge)
    {
        const QString key = QString::fromLatin1(id);
        hub::ServiceRow entry = row(key, QString::fromLatin1(name), QString::fromLatin1(url), QStringLiteral("builtin:") + key, status);
        entry.service.builtIn = true;
        entry.memoryBytes = megabytes * mega;
        entry.badge = badge;
        entry.state.hasView = megabytes > 0;
        snapshot.services.append(entry);
    };
    add("gmail", "Gmail", "https://mail.google.com/", ServiceStatus::Active, 151, 0);
    add("calendar", "Calendar", "https://calendar.google.com/", ServiceStatus::Protected, 99, 0);
    add("tasks", "Tasks", "https://tasks.google.com/", ServiceStatus::Sleeping, 0, 0);
    add("discord", "Discord", "https://discord.com/app", ServiceStatus::Idle, 233, 12);
    add("messenger", "Messenger", "https://www.messenger.com/", ServiceStatus::Sleeping, 0, 0);
    add("slack", "Slack", "https://app.slack.com/client", ServiceStatus::Idle, 193, 3);
    add("teams", "Teams", "https://teams.microsoft.com/", ServiceStatus::Unloaded, 0, 0);
    snapshot.services[0].service.keepAlive = true;
    snapshot.services[0].state.canGoBack = true;
    snapshot.services[1].service.keepAlive = true;
    snapshot.services[1].state.protection = hub::Protection::KeepAlive;
    snapshot.activeId = QStringLiteral("gmail");
    snapshot.settings.activeServiceId = snapshot.activeId;
    snapshot.totalMemoryBytes = 794 * mega;
    snapshot.shellMemoryBytes = 118 * mega;
    snapshot.update.status = hub::UpdateInfo::Status::UpToDate;
    snapshot.dockSupported = true;
    snapshot.canSlowPages = true;
    snapshot.version = QStringLiteral("1.3.12");
    snapshot.protection.state = hub::DiskProtection::State::Encrypted;
    snapshot.protection.key = hub::DiskProtection::Key::Keyring;
    snapshot.engine = QStringLiteral("Chromium 140");
    return snapshot;
}

/** Records every call and applies the ones that change the snapshot, drawing at once like the real app may. */
class Application : public hub::HubActions
{
public:
    hub::HubSnapshot snapshot = sample();
    QStringList calls;
    QList<hub::PageHost*> hosts;                 ///< Drawn after each change.
    QString saveError;                           ///< What saveService answers.
    hub::ServiceDraft lastDraft;
    std::function<void(const QString&)> onCall;  ///< Runs inside the call, for tests that destroy a window there.

    Application() { hub::motion::ignoreSystem(); }

    void draw()
    {
        for (hub::PageHost* host : QList<hub::PageHost*>(hosts)) { host->render(snapshot); }
    }

    void selectService(const QString& id) override
    {
        snapshot.activeId = id;
        snapshot.settings.activeServiceId = id;
        note(QStringLiteral("select ") + id);
    }
    void reorderServices(const QStringList& ids) override
    {
        place(ids);
        note(QStringLiteral("reorder ") + ids.join(u','));
    }
    void setFolders(const QList<hub::Folder>& folders, const QStringList& ids) override
    {
        if (!ids.isEmpty()) { place(ids); }
        snapshot.folders = hub::folders::normalized(folders, hub::format::railIds(snapshot));
        QStringList all;
        for (const hub::Folder& one : std::as_const(snapshot.folders)) { all.append((one.isOpen ? u'-' : u'+') + one.name + u'(' + one.apps.join(u',') + u')'); }
        note(QStringLiteral("folders ") + all.join(u' '));
    }
    QString saveService(const hub::ServiceDraft& draft) override
    {
        lastDraft = draft;
        if (!saveError.isEmpty())
        {
            note(QStringLiteral("refuse"));
            return saveError;
        }
        change(draft.id, [&](hub::ServiceRow& entry) { entry.service.name = draft.name; });
        note(QStringLiteral("save ") + draft.name);
        return {};
    }
    void removeService(const QString& id, bool deleteData) override
    {
        snapshot.services.removeIf([&](const hub::ServiceRow& entry) { return entry.service.id == id; });
        note(QStringLiteral("remove %1 %2").arg(id, deleteData ? QStringLiteral("wipe") : QStringLiteral("keep")));
    }
    void setServiceEnabled(const QString& id, bool enabled) override
    {
        change(id, [&](hub::ServiceRow& entry) { entry.service.enabled = enabled; });
        note(QStringLiteral("enable %1 %2").arg(id).arg(enabled));
    }
    void setWhenUnused(const QString& id, hub::WhenUnused way) override
    {
        change(id, [&](hub::ServiceRow& entry)
        {
            entry.service.keepAlive = way == hub::WhenUnused::StayAwake;
            entry.service.shortChecks = entry.isChecked = way == hub::WhenUnused::Check;
        });
        const QString word = way == hub::WhenUnused::StayAwake ? QStringLiteral("awake")
            : way == hub::WhenUnused::Check ? QStringLiteral("check") : QStringLiteral("sleep");
        note(QStringLiteral("unused %1 %2").arg(id, word));
    }
    void setServiceNotifications(const QString& id, const hub::NotificationSettings& settings) override
    {
        change(id, [&](hub::ServiceRow& entry) { entry.service.notifications = settings; });
        note(QStringLiteral("notifications %1 %2 %3").arg(id).arg(settings.desktopEnabled).arg(settings.badgeEnabled));
    }
    void setZoom(const QString& id, double factor) override
    {
        change(id, [&](hub::ServiceRow& entry) { entry.service.zoom = factor; });
        note(QStringLiteral("zoom %1 %2").arg(id).arg(factor));
    }
    void sleepService(const QString& id) override { note(QStringLiteral("sleep ") + id); }
    void clearData(const QString& id) override { note(QStringLiteral("clearData ") + id); }
    void resetPermissions(const QString& id) override { note(QStringLiteral("resetPermissions ") + id); }
    void openInBrowser(const QString& id) override { note(QStringLiteral("browser ") + id); }
    void sendTestAlert(const QString& id) override { note(QStringLiteral("testAlert ") + id); }
    void addProgram(const QString& id) override
    {
        if (const auto* program = hub::programs::byId(id)) { snapshot.programs.append({ program->key, int(snapshot.services.size()) }); }
        note(QStringLiteral("add ") + id);
    }
    void openProgram(const QString& id) override { note(QStringLiteral("open ") + id); }
    void removeProgram(const QString& id) override
    {
        snapshot.programs.removeIf([&](const hub::ProgramEntry& entry) { return hub::programs::idOf(entry.key) == id; });
        note(QStringLiteral("drop ") + id);
    }
    void reload(bool bypassCache) override { note(QStringLiteral("reload %1").arg(bypassCache)); }
    void reloadService(const QString& id) override { note(QStringLiteral("reload ") + id); }
    void startAfresh(const QString& id) override { note(QStringLiteral("start afresh ") + id); }
    void goBack() override { note(QStringLiteral("back")); }
    void goForward() override { note(QStringLiteral("forward")); }
    void goHome() override { note(QStringLiteral("home")); }
    void find(const QString& text, bool forward) override { note(QStringLiteral("find '%1' %2").arg(text).arg(forward)); }
    void openDevTools() override { note(QStringLiteral("devtools")); }
    void changeSettings(const hub::Settings& settings) override
    {
        snapshot.settings = settings;
        note(QStringLiteral("settings"));
    }
    void encryptSignIns(bool on) override { note(on ? QStringLiteral("encrypt") : QStringLiteral("decrypt")); }
    void askForPassphrase(hub::PassphraseStep step) override { note(QStringLiteral("passphrase %1").arg(int(step))); }
    void enterDockMode() override { note(QStringLiteral("dock")); }
    void enterFullMode() override { note(QStringLiteral("full")); }
    void checkForUpdates() override { note(QStringLiteral("checkUpdates")); }
    void openUpdatePage() override { note(QStringLiteral("openUpdate")); }
    void installUpdate() override { note(QStringLiteral("installUpdate")); }
    void restartForUpdate() override { note(QStringLiteral("restartForUpdate")); }
    void quit() override { note(QStringLiteral("quit")); }

private:
    void place(const QStringList& ids)
    {
        QVector<hub::ServiceRow> next;
        for (const QString& id : ids) { if (const hub::ServiceRow* found = snapshot.find(id)) { next.append(*found); } }
        snapshot.services = next;
        QStringList services;
        for (const hub::ServiceRow& entry : next) { services.append(entry.service.id); }
        snapshot.programs = hub::programs::placedBy(ids, services, snapshot.programs);
    }

    void change(const QString& id, const std::function<void(hub::ServiceRow&)>& edit)
    {
        for (hub::ServiceRow& entry : snapshot.services) { if (entry.service.id == id) { edit(entry); } }
    }

    void note(const QString& call)
    {
        calls.append(call);
        draw();
        if (onCall) { onCall(call); }
    }
};

} // namespace preview
