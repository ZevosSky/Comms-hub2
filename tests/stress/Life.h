/**
 * @file Life.h
 * @brief The program itself, from its start to its end, as main.cpp would run it, but in a folder of its own and away from
 *        the user's desktop.
 */
#pragma once

#include "Trace.h"

#include "core/Types.h"
#include "vault/VaultMount.h"

#include <QList>
#include <QString>

#include <functional>
#include <memory>

namespace hub
{
class HubApp;
class ProfileVault;
}

namespace stress
{

class Pages;

class Life
{
public:
    /** `isEncrypted`: the user has turned that on before. `linkOpened`: the program handed a link to the system. */
    Life(QString folder, Pages& pages, bool isEncrypted, std::function<void()> linkOpened);
    ~Life();

    /** Ten apps with test pages. The ready-made ones are hidden, and lead to test pages too: no real site is ever asked. */
    void writeSettings(const QString& theme, bool dark);
    /** From the next begin() on a new version is prepared, as after a check in the background. Nothing is ever fetched. */
    void offerUpdate() { m_offersUpdate = true; }
    const hub::HubConfig& startSettings() const { return m_start; }

    /** False, with a reason: there is no engine. */
    bool begin(QString* problem);
    /** Ends the program, and looks at what it leaves behind. Not while its event loop runs. */
    QList<Complaint> end();

    hub::HubApp* hub() const { return m_hub.get(); }
    QString dataFolder() const { return m_folder + u"/data"; }
    int count() const { return m_count; }
    bool isEnding() const { return m_quits > 0; }           ///< It has asked to end.

private:
    bool openVault(QString* problem);
    bool isVaultOpen(QString* problem);

    const QString m_folder;
    Pages& m_pages;
    const bool m_isEncrypted;
    const std::function<void()> m_linkOpened;
    hub::HubConfig m_start;
#ifdef Q_OS_LINUX
    hub::VaultMount m_mount;
#endif
    std::unique_ptr<hub::ProfileVault> m_vault;             ///< Only with encryption.
    std::unique_ptr<hub::HubApp> m_hub;
    int m_count = 0;
    int m_quits = 0;
    bool m_offersUpdate = false;
};

} // namespace stress
