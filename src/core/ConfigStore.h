/**
 * @file ConfigStore.h
 * @brief Loads, normalises and saves the settings file; imports the Electron version's settings once.
 *
 * The file is treated as untrusted: wrong types, unknown keys, huge or duplicate entries never crash or escape limits.
 */
#pragma once

#include "core/Types.h"

#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>

#include <functional>

namespace hub
{

inline constexpr int MaxServices = 200;                 ///< More are not kept, whatever the file says.

const QList<Service>& builtInServices();                ///< Gmail, Calendar, Tasks, Discord, Messenger, Slack, Teams.

/**
 * The browser profile an app uses: its own id, except that Google Calendar and Tasks use Gmail's, so one Google sign-in
 * covers all three. A second Google account is added as a custom app, which always gets a profile of its own.
 */
QString profileOf(const QString& serviceId);
/** The name of that profile's folder. The id comes from a file the user can edit, so anything unusual is replaced by a hash. Never with a
 *  dot in it. */
QString profileFolderOf(const QString& serviceId);
/** The name of a profile in Edge, for what profileOf() says. Different ids never share one, also not when only their case differs. */
QString profileNameFor(const QString& serviceId);

struct IconChoice { QString key; QString label; };
const QList<IconChoice>& iconLibrary();                 ///< Icons live in resources as :/icons/<key>.svg

HubConfig defaultConfig();
HubConfig configFromJson(const QJsonObject& json);      ///< Always returns something usable.
QJsonObject configToJson(const HubConfig& config);      ///< Built-ins store only what the user changed.
/** Reads an Electron comms-app-config.json (configVersion 1 or 2). Icons inside `iconsFrom` are copied into `iconsTo`. */
HubConfig configFromElectron(const QJsonObject& json, const QString& iconsFrom, const QString& iconsTo);

/** What the settings in this folder say, for what comes before the program itself: the choice of a platform, and the boxes at the
 *  start. Changes and repairs nothing; where something is wrong it is as without settings. */
Settings savedSettings(const QString& folder);

class ConfigStore : public QObject
{
    Q_OBJECT

public:
    /** `folder` holds hub-config.json, copies of it and icons/. `electronFolder` may be empty; it is only ever read. */
    ConfigStore(QString folder, QString electronFolder, QObject* parent = nullptr);
    ~ConfigStore() override;                            ///< Flushes.

    void load();
    const HubConfig& config() const { return m_config; }
    QString loadProblem() const { return m_problem; }   ///< What the user should know about the last load(). Empty if all went well.
    bool importedFromElectron() const { return m_imported; }

    /** The only way to change anything. Normalises, emits changed() if different, saves within 250 ms. */
    void update(const std::function<void(HubConfig&)>& edit);
    bool flush();

    QString iconsFolder() const;
    /** Copies a picked picture into the icons folder. Refuses files over 2 MB, unknown types and undecodable images. */
    QString adoptIcon(const QString& pickedFile, QString* error);
    void removeUnusedIcons();

signals:
    void changed();
    void saveFailed(const QString& message);

private:
    enum class Import { Missing, Unreadable, Done };
    Import importElectron();
    void adopt(const QJsonObject& json);
    void saveSoon();
    void noteGoodIcons();

    QString m_folder;
    QString m_electronFolder;
    QString m_problem;
    HubConfig m_config;
    QSet<QString> m_goodIcons;                          ///< Pictures the good copy refers to. They stay until the next start.
    QTimer m_saveTimer;
    bool m_dirty = false;
    bool m_goodIsOld = false;                           ///< The good copy still has something that the user has taken back.
    bool m_imported = false;
    bool m_importPending = false;                       ///< The old settings could not be read. Saved, so that every start tries again.
    bool m_keepFile = false;                            ///< A settings file exists but could not be read: never overwrite it.
};

} // namespace hub
