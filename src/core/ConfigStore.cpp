/**
 * @file ConfigStore.cpp
 * @brief The settings model, its JSON form, the import from the Electron version, and the pictures people pick.
 *
 * Reading has two halves. The parsers turn JSON into plain values and drop anything of the wrong type; normalized()
 * then enforces every limit. update() goes through the same normalized(), so no caller can store what a file could not.
 */
#include "core/ConfigStore.h"

#include "core/Folders.h"
#include "core/Geometry.h"
#include "core/Programs.h"
#include "core/UrlPolicy.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSignalBlocker>
#include <QSvgRenderer>
#include <QThread>
#include <QUuid>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <utility>

namespace hub
{

using namespace Qt::StringLiterals;

namespace
{

constexpr qint64 MaxSettingsBytes = 4 * 1024 * 1024;
constexpr qint64 MaxImportBytes = 16 * 1024 * 1024;   // The old file could hold pictures as data: addresses.
constexpr qint64 MaxIconBytes = 2 * 1024 * 1024;
constexpr qint64 MaxIconPixels = 4096 * 4096;         // A small file can unpack to gigabytes.
constexpr int IconSide = 256;
constexpr int MaxSvgDepth = 100;
constexpr qint64 MaxSvgElements = 10000;              // Counted after every <use> and url(#...) is followed.
constexpr qint64 SvgReferenceCost = 20;               // In elements: a mask or blur takes far longer than a shape.
constexpr qint64 SvgFilterStepCost = 100;             // In elements: each step works on every pixel. A drop shadow has about seven.
constexpr qint64 SvgLetterCost = 50;                  // In elements: a letter with an outline is a long path.
constexpr qint64 SvgDashFactor = 1000;                // One line can be thousands of dashes, however few the file spells out.

constexpr QLatin1StringView ImportPending = "importPending"_L1;
constexpr QLatin1StringView FormatVersion = "version"_L1;
constexpr int OurFormat = 1;

constexpr int MaxNameLength = 80;
constexpr int MaxUserAgentLength = 512;
constexpr int MaxVersionLength = 20;
constexpr int MaxOriginsPerService = 100;
constexpr int MaxOrigins = 4000;                      // Keeps the largest possible file below MaxSettingsBytes.
constexpr int MaxOriginLength = 300;
constexpr int MaxAnswersPerOrigin = 4;
constexpr int MaxCorruptFiles = 5;

constexpr double ZoomMin = 0.5;
constexpr double ZoomMax = 2.0;
constexpr int DockHeightMin = 280;
constexpr int DockHeightMax = 720;
constexpr int SleepOptions[] = { 5, 10, 15, 30, 60 };
constexpr int MaxWindowCoordinate = 100000;
constexpr int MaxWindowExtent = 20000;
constexpr int MaxScreenText = 200;                    // The longest maker in Qt's table has 79 letters.

constexpr int SaveDelayMs = 250;
constexpr int FirstRetryMs = 2000;
constexpr int LongestRetryMs = 60000;

constexpr QFile::Permissions OwnerOnly = QFile::ReadOwner | QFile::WriteOwner;

// Virus scanners, indexers and sync tools hold files for a moment on Windows. Elsewhere an error is not going away.
#ifdef Q_OS_WIN
constexpr int FileAttempts = 5;
constexpr Qt::CaseSensitivity PathCase = Qt::CaseInsensitive;
#else
constexpr int FileAttempts = 1;
constexpr Qt::CaseSensitivity PathCase = Qt::CaseSensitive;
#endif

struct CornerName
{
    DockCorner corner;
    QLatin1StringView name;
};
constexpr CornerName CornerNames[] = {
    { DockCorner::TopLeft, "top-left"_L1 },
    { DockCorner::TopRight, "top-right"_L1 },
    { DockCorner::BottomLeft, "bottom-left"_L1 },
    { DockCorner::BottomRight, "bottom-right"_L1 },
};

struct AppearanceName
{
    Appearance appearance;
    QLatin1StringView name;
};
constexpr AppearanceName AppearanceNames[] = {
    { Appearance::System, "system"_L1 },
    { Appearance::Light, "light"_L1 },
    { Appearance::Dark, "dark"_L1 },
};

// ---------------------------------------------------------------------------------------------- text, ids, addresses

/** One trimmed line without control characters or bidi overrides, cut without splitting a character. */
QString singleLine(QString text, int limit)
{
    text.removeIf([](QChar c)
    {
        const char16_t code = c.unicode();
        const bool bidi = (code >= 0x202A && code <= 0x202E) || (code >= 0x2066 && code <= 0x2069);
        return bidi || (c.category() == QChar::Other_Control && !c.isSpace());
    });
    text = text.simplified();
    if (text.size() > limit)
    {
        text.truncate(text.at(limit - 1).isHighSurrogate() ? limit - 1 : limit);
    }
    return text.trimmed();
}

bool isReservedOnWindows(const QString& name)
{
    static const QRegularExpression reserved(QRegularExpression::anchoredPattern(u"con|prn|aux|nul|com[0-9]|lpt[0-9]"_s),
                                             QRegularExpression::CaseInsensitiveOption);
    return reserved.match(name).hasMatch();
}

/** A service id names a folder, so it may hold nothing a file system could read as more than one plain name. */
bool isSafeId(const QString& id)
{
    static const QRegularExpression safe(QRegularExpression::anchoredPattern(u"[A-Za-z0-9_-]{1,64}"_s));
    return safe.match(id).hasMatch() && !isReservedOnWindows(id);
}

/** The same unsafe id always becomes the same new one, so an app finds its profile again. `taken` is lower case. */
QString derivedId(const QString& original, const QSet<QString>& taken)
{
    // FNV-1a. It only has to stay the same between versions, and clashes are resolved below, so there is no need to load
    // a cryptographic library for it.
    quint64 hash = 0xcbf29ce484222325u;
    for (const char byte : original.toUtf8()) { hash = (hash ^ quint8(byte)) * 0x100000001b3u; }
    for (;; ++hash)
    {
        const QString id = u"app-%1"_s.arg(hash, 16, 16, u'0');
        if (!taken.contains(id)) { return id; }
    }
}

const Service* builtInById(const QString& id)
{
    for (const Service& service : builtInServices())
    {
        if (service.id == id) { return &service; }
    }
    return nullptr;
}

bool isLibraryKey(const QString& key)
{
    return std::ranges::any_of(iconLibrary(), [&](const IconChoice& icon) { return icon.key == key; });
}

QString libraryIcon(const QString& key)
{
    return "builtin:"_L1 + key;
}

/** Either a library icon or the plain name of a picture storeIcon() wrote. */
bool isSafeIcon(const QString& icon)
{
    if (icon.startsWith("builtin:"_L1)) { return isLibraryKey(icon.sliced(8)); }
    static const QRegularExpression fileName(QRegularExpression::anchoredPattern(u"([A-Za-z0-9_-]{1,64})\\.png"_s));
    const QRegularExpressionMatch match = fileName.match(icon);
    return match.hasMatch() && !isReservedOnWindows(match.captured(1));
}

/** The address in its canonical form, or an empty one when an app may not use it. */
QUrl usableAddress(QUrl address)
{
    address.setUserInfo(QString()); // A password does not belong in the settings file.
    return url::normalizeServiceAddress(address.toString(QUrl::FullyEncoded)).url;
}

/** Addresses earlier versions stored for a built-in app. They mean "not customised". */
bool isHistoricalAddress(const QString& id, const QUrl& address)
{
    if (id != "messenger"_L1 || address.scheme() != "https"_L1) { return false; }
    const QString host = address.host();
    return (host == "messenger.com"_L1 || host == "www.messenger.com"_L1) && address.path() == "/"_L1
        && address.port() == -1 && !address.hasQuery() && !address.hasFragment();
}

/** A header value: printable ASCII only. Early versions stored a fixed Chrome/135 string; that means "the default". */
QString cleanUserAgent(QString text)
{
    text.removeIf([](QChar c) { return c.unicode() > 0x7E; });
    text = singleLine(text, MaxUserAgentLength);
    return text.contains("Chrome/135."_L1) ? QString() : text;
}

int roundedWithin(double value, int minimum, int maximum, int fallback)
{
    if (!std::isfinite(value)) { return fallback; }
    return int(std::clamp(std::round(value), double(minimum), double(maximum)));
}

std::optional<WindowPlacement> placement(double x, double y, double width, double height, bool maximized)
{
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height)) { return std::nullopt; }
    if (std::abs(x) > MaxWindowCoordinate || std::abs(y) > MaxWindowCoordinate || width <= 0 || height <= 0) { return std::nullopt; }
    const QRect bounds(int(std::round(x)), int(std::round(y)),
                       roundedWithin(width, geometry::MainMinimum.width(), MaxWindowExtent, 0),
                       roundedWithin(height, geometry::MainMinimum.height(), MaxWindowExtent, 0));
    return WindowPlacement { bounds, maximized };
}

// ------------------------------------------------------------------------------------------------------ normalisation

/** Every rule about one service except its id, which depends on the others. Empty when it has no usable address. */
std::optional<Service> normalizedService(const Service& raw, const Service* definition, const Service* previous)
{
    Service service = raw;
    service.builtIn = definition != nullptr;

    service.url = usableAddress(raw.url);
    if (service.url.isEmpty() && previous) { service.url = previous->url; }
    if (definition && (service.url.isEmpty() || isHistoricalAddress(raw.id, service.url))) { service.url = definition->url; }
    if (service.url.isEmpty()) { return std::nullopt; }

    service.name = singleLine(raw.name, MaxNameLength);
    if (service.name.isEmpty() && previous) { service.name = previous->name; }
    if (service.name.isEmpty()) { service.name = definition ? definition->name : u"Untitled App"_s; }

    if (!isSafeIcon(raw.icon) && previous) { service.icon = previous->icon; }
    else if (!isSafeIcon(raw.icon)) { service.icon = definition ? definition->icon : libraryIcon(u"globe"_s); }
    service.zoom = std::isfinite(raw.zoom) ? std::clamp(raw.zoom, ZoomMin, ZoomMax) : 1.0;
    service.userAgent = definition ? definition->userAgent : cleanUserAgent(raw.userAgent);
    if (definition) { service.badgeFromTitle = definition->badgeFromTitle; }
    return service;
}

QHash<QString, bool> normalizedAnswers(const QHash<QString, bool>& raw)
{
    static const QRegularExpression name(QRegularExpression::anchoredPattern(u"[a-z][a-z0-9-]{0,39}"_s));
    QStringList names = raw.keys();
    names.sort();
    QHash<QString, bool> answers;
    for (const QString& permission : std::as_const(names))
    {
        if (answers.size() >= MaxAnswersPerOrigin) { break; }
        const bool allowed = raw.value(permission);
        // Anything can be refused for good, but only what has a box with "Always allow" can be allowed for good.
        static constexpr QLatin1StringView lasting[] { "camera"_L1, "microphone"_L1, "this-computer"_L1, "local-network"_L1 };
        const bool isRememberable = !allowed || std::ranges::any_of(lasting, [&](QLatin1StringView one) { return permission == one; });
        if (isRememberable && name.match(permission).hasMatch()) { answers.insert(permission, allowed); }
    }
    return answers;
}

/** `known` holds the origins already stored. When there are too many, those go first: the newest answer must stick. */
QHash<QString, QHash<QString, bool>> normalizedOrigins(const QHash<QString, QHash<QString, bool>>& raw,
                                                       const QHash<QString, QHash<QString, bool>>& known, int limit)
{
    QStringList origins = raw.keys();
    std::ranges::sort(origins, [&](const QString& a, const QString& b)
    {
        const bool oldA = known.contains(a);
        const bool oldB = known.contains(b);
        return oldA != oldB ? oldB : a < b;
    });
    QHash<QString, QHash<QString, bool>> result;
    for (const QString& origin : std::as_const(origins))
    {
        if (result.size() >= limit) { break; }
        if (origin.size() > MaxOriginLength || url::originOf(QUrl(origin)) != origin) { continue; }
        const QHash<QString, bool> answers = normalizedAnswers(raw.value(origin));
        if (!answers.isEmpty()) { result.insert(origin, answers); }
    }
    return result;
}

/**
 * Makes any config valid. `previous` (may be null) supplies what an edit broke, as the old app did: a bad address or an
 * empty name never replaces a good one, and built-in apps cannot be removed. `renamed` receives original id -> new id.
 */
HubConfig normalized(const HubConfig& raw, const HubConfig* previous, QHash<QString, QString>* renamed = nullptr)
{
    const auto previousById = [&](const QString& id) -> const Service*
    {
        if (!previous) { return nullptr; }
        const auto found = std::ranges::find(previous->services, id, &Service::id);
        return found == previous->services.end() ? nullptr : &*found;
    };

    HubConfig config;
    QHash<QString, QString> newIds;
    QSet<QString> seen;
    // Lower case, because Windows would give "Work" and "work" the same profile folder. Built-ins always keep theirs.
    QSet<QString> taken;
    for (const Service& builtIn : builtInServices()) { taken.insert(builtIn.id); }

    // First the ids that are fine as they are, then new ones for the rest, so a new one never takes an id from the file.
    QList<int> needId;
    int customCount = 0;
    const int customLimit = MaxServices - int(builtInServices().size());
    for (const Service& entry : raw.services)
    {
        Service source = entry;
        source.id = entry.id.trimmed();
        if (!source.id.isEmpty() && seen.contains(source.id)) { continue; }
        const Service* definition = builtInById(source.id);
        if (!definition && customCount >= customLimit) { continue; }
        std::optional<Service> service = normalizedService(source, definition, previousById(source.id));
        if (!service) { continue; }

        seen.insert(source.id);
        if (!definition)
        {
            ++customCount;
            const QString folded = source.id.toLower();
            if (isSafeId(source.id) && !taken.contains(folded)) { taken.insert(folded); }
            else { needId.append(int(config.services.size())); }
        }
        config.services.append(*std::move(service));
    }
    for (const int index : std::as_const(needId))
    {
        Service& service = config.services[index];
        const QString id = service.id.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : derivedId(service.id, taken);
        taken.insert(id);
        if (!service.id.isEmpty()) { newIds.insert(service.id, id); }
        service.id = id;
    }
    for (const Service& builtIn : builtInServices())
    {
        if (seen.contains(builtIn.id)) { continue; }
        const Service* kept = previousById(builtIn.id);
        config.services.append(kept ? *kept : builtIn);
    }

    config.programs = programs::normalized(raw.programs, config.services.size());
    if (!raw.folders.isEmpty())
    {
        QStringList services;
        for (const Service& service : std::as_const(config.services)) { services.append(service.id); }
        const QStringList order = programs::railOrder(services, config.programs);
        QStringList shown = order;
        for (const Service& service : std::as_const(config.services)) { if (!service.enabled) { shown.removeOne(service.id); } }
        QList<Folder> folders = raw.folders;
        for (Folder& folder : folders) { for (QString& app : folder.apps) { app = newIds.value(app, app); } }
        config.folders = folders::normalized(folders, shown);
        for (Folder& folder : config.folders) { folder.name = singleLine(folder.name, MaxNameLength); }
        programs::putInOrder(config, folders::together(order, config.folders));
    }
    config.settings = raw.settings;
    Settings& settings = config.settings;
    const QString wanted = newIds.value(settings.activeServiceId, settings.activeServiceId);
    const auto enabled = std::ranges::find_if(config.services, &Service::enabled);
    const bool usable = std::ranges::any_of(config.services, [&](const Service& s) { return s.enabled && s.id == wanted; });
    settings.activeServiceId = usable ? wanted : enabled != config.services.end() ? enabled->id : QString();
    if (std::ranges::find(SleepOptions, settings.sleepAfterMinutes) == std::end(SleepOptions))
    {
        settings.sleepAfterMinutes = Settings().sleepAfterMinutes;
    }
    // Which themes there are is the interface's business. An id only has to look like one.
    const auto idLetter = [](QChar c) { return (c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9') || c == u'-'; };
    if (settings.theme.isEmpty() || settings.theme.size() > 32 || !std::ranges::all_of(settings.theme, idLetter)) { settings.theme = Settings().theme; }
    settings.dockHeight = std::clamp(settings.dockHeight, DockHeightMin, DockHeightMax);
    // Compared letter by letter with what the system says, so it is kept as it is or not at all.
    if (std::max(settings.dockScreen.name.size(), settings.dockScreen.monitor.size()) > MaxScreenText) { settings.dockScreen = {}; }
    // On a work area too large to matter, only the bubble's own limits are left.
    settings.bubbleSize = geometry::clampBubble(settings.bubbleSize, QRect(0, 0, MaxWindowCoordinate, MaxWindowCoordinate));

    if (raw.mainWindow)
    {
        const QRect& bounds = raw.mainWindow->bounds;
        config.mainWindow = placement(bounds.x(), bounds.y(), double(bounds.right()) - bounds.left() + 1,
                                      double(bounds.bottom()) - bounds.top() + 1, raw.mainWindow->maximized);
        if (!config.mainWindow && previous) { config.mainWindow = previous->mainWindow; }
    }

    QHash<QString, QString> oldIds;
    for (const auto& [original, id] : std::as_const(newIds).asKeyValueRange()) { oldIds.insert(id, original); }
    int originsLeft = MaxOrigins;
    for (const Service& service : std::as_const(config.services))
    {
        const auto answers = raw.permissions.constFind(oldIds.value(service.id, service.id));
        if (answers == raw.permissions.constEnd()) { continue; }
        const auto known = previous ? previous->permissions.value(service.id) : QHash<QString, QHash<QString, bool>>();
        const auto origins = normalizedOrigins(*answers, known, std::min(MaxOriginsPerService, originsLeft));
        originsLeft -= int(origins.size());
        if (!origins.isEmpty()) { config.permissions.insert(service.id, origins); }
    }

    if (renamed) { *renamed = newIds; }
    return config;
}

// --------------------------------------------------------------------------------------------------------------- JSON

/** What a stored entry starts from: the built-in definition, or an empty custom app. */
Service blankService(const QString& id)
{
    if (const Service* definition = builtInById(id)) { return *definition; }
    Service service;
    service.id = id;
    service.icon = libraryIcon(u"globe"_s);
    return service;
}

QUrl addressFrom(const QJsonValue& value, const QUrl& fallback)
{
    return value.isString() ? QUrl(value.toString().trimmed()) : fallback;
}

Settings settingsFromJson(const QJsonObject& json)
{
    Settings settings;
    settings.activeServiceId = json["activeServiceId"_L1].toString(settings.activeServiceId).trimmed();
    settings.notificationsEnabled = json["notificationsEnabled"_L1].toBool(settings.notificationsEnabled);
    settings.memorySaver = json["memorySaver"_L1].toBool(settings.memorySaver);
    settings.sleepAfterMinutes = roundedWithin(json["sleepAfterMinutes"_L1].toDouble(settings.sleepAfterMinutes), 0, 1000, 0);
    settings.slowUnusedPages = json["slowUnusedPages"_L1].toBool(settings.slowUnusedPages);
    settings.toldOfOpenFolder = json["toldOfOpenFolder"_L1].toBool(settings.toldOfOpenFolder);
    settings.installUpdates = json["installUpdates"_L1].toBool(settings.installUpdates);
    settings.lastVersion = singleLine(json["lastVersion"_L1].toString(), MaxVersionLength);
    settings.readyUpdate = singleLine(json["readyUpdate"_L1].toString(), MaxVersionLength);
    settings.triedUpdate = singleLine(json["triedUpdate"_L1].toString(), MaxVersionLength);
    settings.alteredUpdate = singleLine(json["alteredUpdate"_L1].toString(), MaxVersionLength);
    settings.sidebarCollapsed = json["sidebarCollapsed"_L1].toBool(settings.sidebarCollapsed);
    settings.windowMode = json["windowMode"_L1].toString() == "dock"_L1 ? WindowMode::Dock : WindowMode::Full;
    const QString corner = json["dockCorner"_L1].toString();
    for (const CornerName& known : CornerNames)
    {
        if (corner == known.name) { settings.dockCorner = known.corner; }
    }
    settings.dockHeight = roundedWithin(json["dockHeight"_L1].toDouble(settings.dockHeight), 0, MaxWindowExtent, settings.dockHeight);
    const QJsonObject bubble = json["bubbleSize"_L1].toObject();
    const QSize fallback = settings.bubbleSize;
    settings.bubbleSize = { roundedWithin(bubble["width"_L1].toDouble(fallback.width()), 0, MaxWindowExtent, fallback.width()),
                            roundedWithin(bubble["height"_L1].toDouble(fallback.height()), 0, MaxWindowExtent, fallback.height()) };
    settings.closeToTray = json["closeToTray"_L1].toBool(settings.closeToTray);
    settings.launchAtLogin = json["launchAtLogin"_L1].toBool(settings.launchAtLogin);
    settings.startMinimized = json["startMinimized"_L1].toBool(settings.startMinimized);
    settings.askWhereToSave = json["askWhereToSave"_L1].toBool(settings.askWhereToSave);
    settings.theme = json["theme"_L1].toString(settings.theme);
    const QString appearance = json["appearance"_L1].toString();
    for (const AppearanceName& known : AppearanceNames)
    {
        if (appearance == known.name) { settings.appearance = known.appearance; }
    }
    settings.systemTitleBar = json["systemTitleBar"_L1].toBool(settings.systemTitleBar);
    const QJsonObject screen = json["dockScreen"_L1].toObject();
    settings.dockScreen = { screen["name"_L1].toString(), screen["monitor"_L1].toString() };
    return settings;
}

std::optional<WindowPlacement> placementFromJson(const QJsonObject& json, QLatin1StringView maximizedKey)
{
    const QJsonValue x = json["x"_L1];
    const QJsonValue y = json["y"_L1];
    const QJsonValue width = json["width"_L1];
    const QJsonValue height = json["height"_L1];
    if (!x.isDouble() || !y.isDouble() || !width.isDouble() || !height.isDouble()) { return std::nullopt; }
    return placement(x.toDouble(), y.toDouble(), width.toDouble(), height.toDouble(), json[maximizedKey].toBool());
}

/** Both versions store { service: { origin: { permission: "allow" | "block" } } }. */
PermissionMemory permissionsFromJson(const QJsonObject& json)
{
    PermissionMemory memory;
    for (auto service = json.begin(); service != json.end(); ++service)
    {
        const QJsonObject origins = service.value().toObject();
        for (auto origin = origins.begin(); origin != origins.end(); ++origin)
        {
            const QJsonObject answers = origin.value().toObject();
            for (auto answer = answers.begin(); answer != answers.end(); ++answer)
            {
                const QString text = answer.value().toString();
                if (text != "allow"_L1 && text != "block"_L1) { continue; }
                memory[service.key().trimmed()][origin.key()].insert(answer.key(), text == "allow"_L1);
            }
        }
    }
    return memory;
}

QJsonObject permissionsToJson(const PermissionMemory& memory)
{
    QJsonObject json;
    for (const auto& [service, origins] : memory.asKeyValueRange())
    {
        QJsonObject byOrigin;
        for (const auto& [origin, answers] : origins.asKeyValueRange())
        {
            QJsonObject byName;
            for (const auto& [name, allowed] : answers.asKeyValueRange()) { byName.insert(name, allowed ? "allow"_L1 : "block"_L1); }
            byOrigin.insert(origin, byName);
        }
        json.insert(service, byOrigin);
    }
    return json;
}

QJsonObject serviceToJson(const Service& service)
{
    // Only what differs from the starting point is written, so later versions can improve a default.
    const Service blank = blankService(service.id);
    QJsonObject json { { "id"_L1, service.id } };
    if (service.name != blank.name) { json.insert("name"_L1, service.name); }
    if (service.url != blank.url) { json.insert("url"_L1, service.url.toString(QUrl::FullyEncoded)); }
    if (service.icon != blank.icon) { json.insert("icon"_L1, service.icon); }
    if (service.enabled != blank.enabled) { json.insert("enabled"_L1, service.enabled); }
    if (service.keepAlive != blank.keepAlive) { json.insert("keepAlive"_L1, service.keepAlive); }
    if (service.badgeFromTitle != blank.badgeFromTitle) { json.insert("badgeFromTitle"_L1, service.badgeFromTitle); }
    if (service.zoom != blank.zoom) { json.insert("zoom"_L1, service.zoom); }
    if (service.userAgent != blank.userAgent) { json.insert("userAgent"_L1, service.userAgent); }
    if (service.notifications != blank.notifications)
    {
        json.insert("notifications"_L1, QJsonObject { { "desktop"_L1, service.notifications.desktopEnabled },
                                                      { "badge"_L1, service.notifications.badgeEnabled } });
    }
    if (service.toldOfSleep != blank.toldOfSleep) { json.insert("toldOfSleep"_L1, service.toldOfSleep); }
    if (service.shortChecks != blank.shortChecks) { json.insert("shortChecks"_L1, service.shortChecks); }
    return json;
}

// -------------------------------------------------------------------------------------------------------------- files

template <typename Operation>
bool withRetries(const Operation& operation)
{
    for (int attempt = 0; attempt < FileAttempts; ++attempt)
    {
        if (attempt > 0) { QThread::msleep(5ul << attempt); }
        if (operation()) { return true; }
    }
    return false;
}

/** Creates the folder for this user alone. An existing one is left as it is. */
bool ensurePrivateFolder(const QString& path)
{
    const QFileInfo info(path);
    if (info.isDir()) { return true; }
    if (path.isEmpty() || !QDir().mkpath(info.absolutePath())) { return false; }
#ifdef Q_OS_WIN
    // Folders below AppData already inherit private access; an explicit list would lock out backups.
    return QDir().mkdir(path);
#else
    return QDir().mkdir(path, OwnerOnly | QFile::ExeOwner);
#endif
}

enum class ReadResult { Ok, Missing, TooLarge, Failed };

ReadResult readCapped(const QString& path, qint64 limit, QByteArray& bytes)
{
    const QFileInfo info(path);
    if (!info.exists()) { return info.isSymLink() ? ReadResult::Failed : ReadResult::Missing; }
    if (!info.isFile()) { return ReadResult::Failed; } // Reading a pipe would never end.
    const bool read = withRetries([&]
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) { return false; }
        bytes = file.read(limit + 1);
        return file.error() == QFileDevice::NoError;
    });
    if (!read) { return ReadResult::Failed; }
    return bytes.size() > limit ? ReadResult::TooLarge : ReadResult::Ok;
}

bool writePrivately(const QString& path, const QByteArray& bytes, QString& error)
{
    return withRetries([&]
    {
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly))
        {
            file.setPermissions(OwnerOnly); // Best effort: some USB and network drives have no permissions.
            if (file.write(bytes) == bytes.size() && file.commit()) { return true; }
        }
        error = file.errorString();
        return false;
    });
}

/** A copy that is there already is not written again. */
bool keepCopy(const QString& path, const QByteArray& bytes)
{
    QByteArray present;
    QString error;
    return (readCapped(path, MaxSettingsBytes, present) == ReadResult::Ok && present == bytes) || writePrivately(path, bytes, error);
}

/**
 * What a write leaves behind that was ended in the middle: "hub-config.json.CRDWXg". It can hold what was removed since. No
 * word mixes capitals and small letters like that, so a copy that the user has named "hub-config.json.backup" stays.
 */
void removeInterruptedWrites(QDir folder)
{
    static const QRegularExpression ours(QRegularExpression::anchoredPattern(
        u"hub-config(?:\\.good|\\.v[0-9]+)?\\.json\\.(?=[A-Z]*[a-z])(?=[A-Za-z][a-z]*[A-Z])[A-Za-z]{6}"_s));
    const QStringList names = folder.entryList({ u"hub-config.*"_s }, QDir::Files);
    for (const QString& name : names) { if (ours.match(name).hasMatch()) { folder.remove(name); } }
}

/** The user took something back, and the good copy must not know it any longer. */
bool takesBack(const HubConfig& before, const HubConfig& after)
{
    const bool lostApp = std::ranges::any_of(before.services, [&](const Service& one)
    {
        return std::ranges::none_of(after.services, [&](const Service& other) { return other.id == one.id; });
    });
    const bool lostProgram = std::ranges::any_of(before.programs, [&](const ProgramEntry& one)
    {
        return std::ranges::none_of(after.programs, [&](const ProgramEntry& other) { return other.key == one.key; });
    });
    return before.permissions != after.permissions || lostApp || lostProgram;
}

/** Every site has to ask again. What the user has blocked stays blocked. */
void forgetAllowed(PermissionMemory& permissions)
{
    permissions.removeIf([](std::pair<const QString&, PermissionMemory::mapped_type&> app)
    {
        app.second.removeIf([](std::pair<const QString&, QHash<QString, bool>&> site)
        {
            site.second.removeIf([](std::pair<const QString&, bool&> answer) { return answer.second; });
            return site.second.isEmpty();
        });
        return app.second.isEmpty();
    });
}

/** The root object, or nothing when the text is not JSON or its main parts have the wrong type. */
std::optional<QJsonObject> parseSettings(const QByteArray& bytes, std::initializer_list<QLatin1StringView> objects)
{
    const QJsonDocument document = QJsonDocument::fromJson(bytes);
    if (!document.isObject()) { return std::nullopt; }
    const QJsonObject json = document.object();
    if (json.contains("services"_L1) && !json["services"_L1].isArray()) { return std::nullopt; }
    for (const QLatin1StringView key : objects)
    {
        if (json.contains(key) && !json[key].isObject()) { return std::nullopt; }
    }
    return json;
}

/** Renames a damaged settings file next to itself and returns the new name, or an empty string if that failed. */
QString moveAside(const QString& path)
{
    const QDir folder = QFileInfo(path).dir();
    const QString stem = "hub-config.corrupt-"_L1 + QDateTime::currentDateTimeUtc().toString(u"yyyyMMdd-HHmmss-zzz"_s);
    QString name = stem + ".json"_L1;
    // An underscore, because it sorts after the dot: of two in the same millisecond the later one must count as newer.
    for (int copy = 2; folder.exists(name); ++copy) { name = stem + u'_' + QString::number(copy) + ".json"_L1; }
    if (!withRetries([&] { return QFile::rename(path, folder.filePath(name)); })) { return QString(); }
    QFile::setPermissions(folder.filePath(name), OwnerOnly);

    // The name holds the time, so the first ones are the oldest. The new one stays even if the clock was set back.
    QStringList others = folder.entryList({ u"hub-config.corrupt-*.json"_s }, QDir::Files, QDir::Name);
    others.removeOne(name);
    while (others.size() >= MaxCorruptFiles) { QFile::remove(folder.filePath(others.takeFirst())); }
    return name;
}

// ----------------------------------------------------------------------------------------------------------- pictures

QString unreadablePicture()
{
    return u"That picture could not be read."_s;
}

/** Recognised by content. Only these decoders ever see a picked file, whatever other image plug-ins are installed. */
QByteArray rasterFormat(const QByteArray& bytes)
{
    if (bytes.startsWith("\x89PNG\r\n\x1a\n")) { return "png"; }
    if (bytes.startsWith("\xff\xd8\xff")) { return "jpeg"; }
    if (bytes.startsWith("GIF87a") || bytes.startsWith("GIF89a")) { return "gif"; }
    if (bytes.startsWith("RIFF") && bytes.size() > 12 && bytes.sliced(8, 4) == "WEBP") { return "webp"; }
    if (bytes.startsWith(QByteArrayView("\x00\x00\x01\x00", 4))) { return "ico"; }
    return {};
}

QImage decodeRaster(const QByteArray& bytes, qint64 maxPixels, QString& problem)
{
    problem = unreadablePicture();
    const QByteArray format = rasterFormat(bytes);
    if (format.isEmpty()) { return {}; }
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, format);
    reader.setAutoDetectImageFormat(false);
    reader.setAutoTransform(true);
    if (format == "ico")
    {
        // An icon file holds several sizes, often the smallest first.
        int best = 0;
        qint64 bestArea = 0;
        for (int index = 0; index < std::min(reader.imageCount(), 64) && reader.jumpToImage(index); ++index)
        {
            const qint64 area = qint64(reader.size().width()) * reader.size().height();
            if (area > bestArea)
            {
                best = index;
                bestArea = area;
            }
        }
        reader.jumpToImage(best);
    }
    const QSize size = reader.size();
    if (size.isEmpty()) { return {}; }
    if (qint64(size.width()) * size.height() > maxPixels)
    {
        problem = u"That picture is too large. Choose one of at most 4096 x 4096 pixels."_s;
        return {};
    }
    const QImage image = reader.read();
    if (!image.isNull()) { problem.clear(); }
    return image;
}

/** Part of an SVG that has an id, with what it draws and what it refers to. */
struct SvgGroup
{
    qint64 elements = 0;
    QList<int> children;
    QStringList references;
    qint64 cost = -1;       ///< Elements drawn once every reference is followed. -1: not counted yet.
    bool counting = false;
};

constexpr int RepeatedId = -1;

/**
 * Counts what drawing a group takes. A few <use> elements that refer to each other in layers can stand for billions of
 * shapes and freeze the app, and one that refers to itself never ends. Returns more than MaxSvgElements for both, and
 * for a reference to a repeated id, because which element it means is up to the renderer.
 */
qint64 drawnElements(QList<SvgGroup>& groups, const QHash<QString, int>& ids, int index, int depth)
{
    if (index == RepeatedId) { return MaxSvgElements + 1; }
    SvgGroup& group = groups[index];
    if (group.cost >= 0) { return group.cost; }
    if (group.counting || depth > MaxSvgDepth) { return MaxSvgElements + 1; }
    group.counting = true;
    qint64 cost = group.elements;
    for (const int child : std::as_const(group.children)) { cost += drawnElements(groups, ids, child, depth + 1); }
    for (const QString& id : std::as_const(group.references))
    {
        if (cost > MaxSvgElements) { break; }
        cost += SvgReferenceCost;
        const auto target = ids.constFind(id);
        if (target != ids.constEnd()) { cost += drawnElements(groups, ids, *target, depth + 1); }
    }
    group.counting = false;
    group.cost = std::min(cost, MaxSvgElements + 1);
    return group.cost;
}

/** How many numbers a path or a list of points has: each corner takes about as long to draw as a small shape. */
qint64 numbersIn(QStringView text)
{
    qint64 count = 0;
    bool inside = false;
    bool point = false;
    for (const QChar c : text)
    {
        const bool digit = c >= u'0' && c <= u'9';
        const bool starts = digit ? !inside : c == u'.' && (!inside || point); // "0.5.5" is two numbers.
        if (starts) { ++count; }
        inside = digit || c == u'.';
        point = c == u'.' || (digit && point && !starts);
    }
    return count;
}

/** Collects the ids that url(#id) names. False when the text names anything outside the picture. */
bool collectCssReferences(const QString& css, QStringList& references)
{
    if (css.contains("@import"_L1, Qt::CaseInsensitive)) { return false; }
    static const QRegularExpression any(u"url\\s*\\("_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression internal(u"\\Gurl\\s*\\(\\s*[\"']?\\s*#([^\"')\\s]+)"_s,
                                             QRegularExpression::CaseInsensitiveOption);
    for (auto it = any.globalMatch(css); it.hasNext();)
    {
        const QRegularExpressionMatch match = internal.match(css, it.next().capturedStart());
        if (!match.hasMatch()) { return false; }
        references.append(match.captured(1));
    }
    return true;
}

/** True for a picture inside the SVG that is itself a small raster. `pixelsLeft` is shared by all of them. */
bool isSafeEmbeddedPicture(const QString& address, qint64& pixelsLeft)
{
    static const QRegularExpression raster(
        QRegularExpression::anchoredPattern(u"data:image/(?:png|jpe?g|gif|webp);base64,([A-Za-z0-9+/=\\s]++)"_s));
    const QRegularExpressionMatch match = raster.match(address);
    if (!match.hasMatch()) { return false; }
    QString problem;
    const QImage image = decodeRaster(QByteArray::fromBase64(match.captured(1).toLatin1()), pixelsLeft, problem);
    pixelsLeft -= qint64(image.width()) * image.height();
    return !image.isNull();
}

bool hasDashes(const QString& css)
{
    static const QRegularExpression dashes(u"dasharray(?!\\s*:\\s*none)"_s, QRegularExpression::CaseInsensitiveOption);
    return dashes.match(css).hasMatch();
}

/** Why this SVG is refused, or an empty string. */
QString svgProblem(const QByteArray& bytes)
{
    const QString active = u"That SVG contains a script or refers to another file, so it can't be used."_s;
    const QString heavy = u"That SVG is too complicated for an icon."_s;
    static const QSet<QString> refusedElements { u"script"_s, u"handler"_s, u"listener"_s, u"foreignobject"_s, u"iframe"_s,
                                                 u"object"_s, u"embed"_s, u"audio"_s, u"video"_s };

    QList<SvgGroup> groups { SvgGroup() };
    QHash<QString, int> ids;
    QList<int> open;          // The group each open element belongs to.
    QString style;            // Text of the open <style>. It can arrive in pieces that are only harmful together.
    int styleDepth = 0;
    int textDepth = 0;
    bool dashed = false;
    QStringList styleReferences;
    QSet<QString> plainTargets;
    qint64 elements = 0;
    qint64 pixelsLeft = MaxIconPixels;

    QXmlStreamReader xml(bytes);
    while (!xml.atEnd())
    {
        switch (xml.readNext())
        {
        case QXmlStreamReader::DTD:
        case QXmlStreamReader::EntityReference:
        case QXmlStreamReader::ProcessingInstruction:
            return active;
        case QXmlStreamReader::StartElement:
        {
            const QString element = xml.name().toString().toLower();
            if (open.isEmpty() && element != "svg"_L1) { return unreadablePicture(); }
            if (refusedElements.contains(element)) { return active; }
            if (element == "glyph"_L1 || element == "missing-glyph"_L1) { return heavy; } // Drawn once for every letter.
            if (open.size() >= MaxSvgDepth || ++elements > MaxSvgElements) { return heavy; }

            const QXmlStreamAttributes attributes = xml.attributes();
            int group = open.isEmpty() ? 0 : open.constLast();
            const QString id = attributes.value("id"_L1).toString();
            if (!id.isEmpty() && ids.contains(id)) { ids.insert(id, RepeatedId); }
            else if (!id.isEmpty())
            {
                const int own = int(groups.size());
                ids.insert(id, own);
                groups[group].children.append(own);
                groups.append(SvgGroup());
                group = own;
                if (element.endsWith("gradient"_L1) || element == "clippath"_L1) { plainTargets.insert(id); }
            }
            open.append(group);
            const qint64 numbers = numbersIn(attributes.value("d"_L1)) + numbersIn(attributes.value("points"_L1));
            groups[group].elements += (element.startsWith("fe"_L1) ? SvgFilterStepCost : 1) + numbers;

            for (const QXmlStreamAttribute& attribute : attributes)
            {
                const QString name = attribute.name().toString().toLower();
                const QString value = attribute.value().toString();
                const bool changesLink = name == "attributename"_L1 && value.endsWith("href"_L1, Qt::CaseInsensitive);
                if (name.startsWith("on"_L1) || name == "base"_L1 || changesLink) { return active; }
                if (name == "href"_L1 || name == "src"_L1)
                {
                    if (value.startsWith(u'#')) { groups[group].references.append(value.sliced(1)); }
                    else if (!isSafeEmbeddedPicture(value, pixelsLeft)) { return active; }
                    continue;
                }
                // A backslash can spell "url" in a way this check would not see.
                if (name == "style"_L1 && value.contains(u'\\')) { return active; }
                QStringList& references = groups[group].references;
                const qsizetype before = references.size();
                if (!collectCssReferences(value, references)) { return active; }
                // A marker is drawn at every corner of the path.
                if (references.size() > before && (name.startsWith("marker"_L1) || value.contains("marker"_L1, Qt::CaseInsensitive)))
                {
                    const QStringList drawn = references.sliced(before);
                    for (qint64 i = 1; i < numbers && references.size() <= MaxSvgElements / SvgReferenceCost; ++i) { references += drawn; }
                }
                dashed = dashed || hasDashes(name + u':' + value);
            }
            if (element == "style"_L1 && styleDepth == 0) { styleDepth = int(open.size()); }
            if (element.startsWith("text"_L1) && textDepth == 0) { textDepth = int(open.size()); }
            break;
        }
        case QXmlStreamReader::Characters:
            if (styleDepth > 0) { style += xml.text(); }
            if (textDepth > 0) { groups[open.constLast()].elements += SvgLetterCost * xml.text().trimmed().size(); }
            break;
        case QXmlStreamReader::EndElement:
            if (styleDepth == open.size())
            {
                if (style.contains(u'\\') || !collectCssReferences(style, styleReferences)) { return active; }
                dashed = dashed || hasDashes(style);
                style.clear();
                styleDepth = 0;
            }
            if (textDepth == open.size()) { textDepth = 0; }
            open.removeLast();
            break;
        default:
            break;
        }
    }
    if (xml.hasError() || elements == 0) { return unreadablePicture(); }
    // How many elements a style rule applies to is unknown here, so rules may only name what is cheap to draw.
    const bool cheapStyle = std::ranges::all_of(styleReferences, [&](const QString& id)
    {
        return !ids.contains(id) || (plainTargets.contains(id) && ids.value(id) != RepeatedId);
    });
    if (!cheapStyle) { return heavy; }
    return drawnElements(groups, ids, 0, 0) * (dashed ? SvgDashFactor : 1) > MaxSvgElements ? heavy : QString();
}

QImage decodeSvg(const QByteArray& bytes, QString& problem)
{
    problem = svgProblem(bytes);
    if (!problem.isEmpty()) { return {}; }
    problem = unreadablePicture();
    QSvgRenderer renderer;
    if (!renderer.load(bytes)) { return {}; }
    renderer.setAspectRatioMode(Qt::KeepAspectRatio);
    QImage image(IconSide, IconSide, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    renderer.render(&painter, QRectF(image.rect()));
    painter.end();
    problem.clear();
    return image;
}

bool isInvisible(const QImage& image)
{
    for (int y = 0; y < image.height(); ++y)
    {
        const auto* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        if (std::any_of(line, line + image.width(), [](QRgb pixel) { return qAlpha(pixel) != 0; })) { return false; }
    }
    return true;
}

/**
 * Decodes a picture and writes it as a new PNG of at most 256 x 256. Returns the file name, or an empty string.
 *
 * An SVG is drawn once, here, and kept as a PNG as well: what the app loads at every start is always a file it wrote.
 */
QString storeIcon(const QByteArray& bytes, const QString& folder, QString& problem)
{
    if (bytes.isEmpty())
    {
        problem = u"That picture is empty."_s;
        return {};
    }
    const bool raster = !rasterFormat(bytes).isEmpty();
    if (!raster && !bytes.contains('<'))
    {
        problem = u"Choose a PNG, JPEG, GIF, WebP, ICO or SVG picture."_s;
        return {};
    }
    QImage image = raster ? decodeRaster(bytes, MaxIconPixels, problem) : decodeSvg(bytes, problem);
    if (image.isNull()) { return {}; }

    if (image.width() > IconSide || image.height() > IconSide)
    {
        const QSize fitted = image.size().scaled(IconSide, IconSide, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
        image = image.scaled(fitted, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    image = image.convertToFormat(QImage::Format_ARGB32);
    if (isInvisible(image))
    {
        problem = u"That picture has nothing to show."_s;
        return {};
    }
    // A bare copy of the pixels leaves behind the text a photo carries, such as its author or its location.
    const QImage pixels = QImage(image.constBits(), image.width(), image.height(), image.bytesPerLine(), image.format()).copy();
    QByteArray png;
    QBuffer output(&png);
    output.open(QIODevice::WriteOnly);
    const QString name = QUuid::createUuid().toString(QUuid::WithoutBraces) + ".png"_L1;
    QString error;
    if (!pixels.save(&output, "PNG") || !ensurePrivateFolder(folder) || !writePrivately(QDir(folder).filePath(name), png, error))
    {
        problem = u"That picture could not be saved. "_s + error;
        return {};
    }
    return name;
}

// --------------------------------------------------------------------------------------------- import from Electron

/** The bytes of a data: address with a picture type, or nothing. */
QByteArray pictureFromDataAddress(const QString& source)
{
    static const QRegularExpression header(u"\\Adata:image/(?:png|jpe?g|gif|webp|svg\\+xml)((?:;[^;,]{0,100}){0,5}),"_s,
                                           QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = header.match(source.left(600));
    // Percent encoding makes a picture at most three times as long.
    if (!match.hasMatch() || source.size() > MaxIconBytes * 3) { return {}; }
    QByteArray bytes = QByteArray::fromPercentEncoding(source.sliced(match.capturedEnd()).toUtf8());
    if (match.captured(1).endsWith(";base64"_L1, Qt::CaseInsensitive)) { bytes = QByteArray::fromBase64(bytes); }
    return bytes.size() <= MaxIconBytes ? bytes : QByteArray();
}

/**
 * The file a stored path or file: address names, if it lies inside `folder`. Judged by its spelling before anything
 * touches the disk: merely looking at \\server\share makes Windows send the user's credentials there.
 */
QString fileInside(const QString& source, const QString& folder)
{
    if (folder.isEmpty() || source.contains(QChar(u'\0'))) { return {}; }
    QString path = source;
    if (source.startsWith("file:"_L1, Qt::CaseInsensitive))
    {
        // Early versions wrote "file://C:/...", which a URL parser reads as a server called "C".
        static const QRegularExpression drive(u"\\Afile://([A-Za-z]:[/\\\\])"_s, QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch match = drive.match(source);
        path = match.hasMatch() ? QUrl::fromPercentEncoding(source.sliced(match.capturedStart(1)).toUtf8())
                                : QUrl(source).toLocalFile();
    }
    path = QDir::cleanPath(QDir::fromNativeSeparators(path));
    const QString root = QDir::cleanPath(QDir::fromNativeSeparators(folder));
    if (!path.startsWith(root + u'/', PathCase)) { return {}; }

    // Then by where it really is: a link inside the folder may lead out of it.
    const QString real = QFileInfo(path).canonicalFilePath();
    const QString realRoot = QFileInfo(root).canonicalFilePath();
    return !realRoot.isEmpty() && real.startsWith(realRoot + u'/', PathCase) ? real : QString();
}

/** The library icon whose old data: address this is, or an empty string. */
QString libraryKeyOf(const QByteArray& picture)
{
    // The old app wrote the same drawings with single quotes.
    const QByteArray drawing = QByteArray(picture).replace('\'', '"').trimmed();
    for (const IconChoice& icon : iconLibrary())
    {
        QFile resource(u":/icons/"_s + icon.key + ".svg"_L1);
        if (resource.open(QIODevice::ReadOnly) && resource.readAll().trimmed() == drawing) { return icon.key; }
    }
    return {};
}

/**
 * The built-in app a hand-made one stands for. The old app had no Calendar or Tasks, so people added their addresses.
 * Only their main pages count: an embedded or booking page is something else.
 */
QString builtInForAddress(const QUrl& url)
{
    static const QRegularExpression calendar(QRegularExpression::anchoredPattern(
        u"(?:/calendar)?(?:/[ub]/[0-9]{1,3})?(?:/render|/r(?:/.*)?)?/?"_s));
    static const QRegularExpression tasks(u"/r/tasks(?:/|\\z)"_s);
    if (url.scheme() != "https"_L1 && url.scheme() != "http"_L1) { return {}; }
    const QString host = url.host().toLower();
    const QString path = url.path();
    if (host == "tasks.google.com"_L1) { return u"tasks"_s; }
    const bool onCalendar = host == "calendar.google.com"_L1 || (host == "www.google.com"_L1 && path.startsWith("/calendar"_L1));
    if (!onCalendar || !calendar.match(path).hasMatch()) { return {}; }
    return tasks.match(path).hasMatch() ? u"tasks"_s : u"calendar"_s;
}

/** Turns an old iconSource and iconKey into a library icon or a new file in `iconsTo`. Empty: use the default. */
QString importIcon(const Service& service, const QString& source, const QString& key, const QString& iconsFrom,
                   const QString& iconsTo)
{
    const QString fallback = isLibraryKey(key) ? libraryIcon(key) : QString();
    if (source.isEmpty()) { return fallback; }

    QByteArray bytes = pictureFromDataAddress(source);
    if (const QString known = libraryKeyOf(bytes); !known.isEmpty()) { return libraryIcon(known); }
    // Version 1 froze its own drawing into every built-in app. It means "the default", even if the drawing has changed.
    const bool frozen = service.builtIn && (key.isEmpty() || key == service.id) && source.startsWith("data:image/svg"_L1);
    if (frozen || iconsTo.isEmpty()) { return fallback; }

    if (bytes.isEmpty())
    {
        const QString path = fileInside(source, iconsFrom);
        if (path.isEmpty() || readCapped(path, MaxIconBytes, bytes) != ReadResult::Ok) { return fallback; }
    }
    QString problem;
    const QString stored = storeIcon(bytes, iconsTo, problem);
    return stored.isEmpty() ? fallback : stored;
}

/** True when the two differ at most in what changes by merely using the program, or follows the login item at each start. */
bool sameSetUp(HubConfig a, const HubConfig& b)
{
    a.mainWindow = b.mainWindow;
    a.settings.activeServiceId = b.settings.activeServiceId;
    a.settings.sidebarCollapsed = b.settings.sidebarCollapsed;
    a.settings.launchAtLogin = b.settings.launchAtLogin;
    a.settings.lastVersion = b.settings.lastVersion;
    a.settings.readyUpdate = b.settings.readyUpdate;
    a.settings.triedUpdate = b.settings.triedUpdate;
    a.settings.alteredUpdate = b.settings.alteredUpdate;
    for (qsizetype i = 0; i < std::min(a.services.size(), b.services.size()); ++i) { a.services[i].toldOfSleep = b.services[i].toldOfSleep; }
    for (qsizetype i = 0; i < std::min(a.folders.size(), b.folders.size()); ++i) { a.folders[i].isOpen = b.folders[i].isOpen; }
    return a == b;
}

} // namespace

// --------------------------------------------------------------------------------------------------------- public API

const QList<Service>& builtInServices()
{
    static const QList<Service> services = []
    {
        const auto builtIn = [](const QString& id, const QString& name, const QString& address)
        {
            Service service;
            service.id = id;
            service.name = name;
            service.url = QUrl(address);
            service.icon = libraryIcon(id);
            service.builtIn = true;
            return service;
        };
        QList<Service> list {
            builtIn(u"gmail"_s, u"Gmail"_s, u"https://mail.google.com/mail/u/0/#inbox"_s),
            builtIn(u"calendar"_s, u"Calendar"_s, u"https://calendar.google.com/calendar/u/0/r"_s),
            builtIn(u"tasks"_s, u"Tasks"_s, u"https://tasks.google.com/"_s),
            builtIn(u"discord"_s, u"Discord"_s, u"https://discord.com/app"_s),
            builtIn(u"messenger"_s, u"Messenger"_s, u"https://www.facebook.com/messages/"_s),
            builtIn(u"slack"_s, u"Slack"_s, u"https://app.slack.com/client"_s),
            builtIn(u"teams"_s, u"Teams"_s, u"https://teams.microsoft.com/v2/"_s),
        };
        for (Service& service : list)
        {
            // Slack's title never carries a count; its badge comes from notifications. Calendar's title holds dates, and
            // Tasks has nothing unread.
            service.badgeFromTitle = service.id != "slack"_L1 && service.id != "calendar"_L1 && service.id != "tasks"_L1;
        }
        return list;
    }();
    return services;
}

QString profileOf(const QString& serviceId)
{
    // No custom app can have these ids: normalized() keeps the built-in ones for the built-ins.
    return serviceId == "calendar"_L1 || serviceId == "tasks"_L1 ? u"gmail"_s : serviceId;
}

QString profileFolderOf(const QString& serviceId)
{
    const QString id = profileOf(serviceId);
    static const QRegularExpression plain(u"\\A[A-Za-z0-9][A-Za-z0-9_-]{0,63}\\z"_s);
    if (plain.match(id).hasMatch()) { return id; }
    return "id-"_L1 + QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString profileNameFor(const QString& serviceId)
{
    // Edge compares names without case and allows few characters, so anything unusual goes through a digest.
    constexpr qsizetype MaxPlainLength = 50;
    const bool plain = !serviceId.isEmpty() && serviceId.size() <= MaxPlainLength &&
                       std::ranges::all_of(serviceId, [](QChar c)
                       { return (c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9') || c == u'-' || c == u'_'; });
    if (plain) { return u"app-"_s + serviceId; }
    const QByteArray digest = QCryptographicHash::hash(serviceId.toUtf8(), QCryptographicHash::Sha256).toHex();
    // 56 bits short of the full digest, to stay under Edge's limit of 64 characters. "id." cannot start a plain name.
    return u"id."_s + QLatin1StringView(digest.first(MaxPlainLength));
}

const QList<IconChoice>& iconLibrary()
{
    static const QList<IconChoice> icons {
        { u"gmail"_s, u"Gmail"_s },
        { u"calendar"_s, u"Calendar"_s },
        { u"tasks"_s, u"Tasks"_s },
        { u"discord"_s, u"Discord"_s },
        { u"messenger"_s, u"Messenger"_s },
        { u"slack"_s, u"Slack"_s },
        { u"teams"_s, u"Teams"_s },
        { u"globe"_s, u"Generic Web App"_s },
    };
    return icons;
}

HubConfig defaultConfig()
{
    HubConfig config;
    config.services = builtInServices();
    return config;
}

HubConfig configFromJson(const QJsonObject& json)
{
    HubConfig raw;
    const QJsonArray services = json["services"_L1].toArray();
    for (const QJsonValue& entry : services)
    {
        const QJsonObject stored = entry.toObject();
        const QString id = stored["id"_L1].toString().trimmed();
        if (id.isEmpty()) { continue; }
        Service service = blankService(id);
        service.name = stored["name"_L1].toString(service.name);
        service.url = addressFrom(stored["url"_L1], service.url);
        service.icon = stored["icon"_L1].toString(service.icon);
        service.enabled = stored["enabled"_L1].toBool(service.enabled);
        service.keepAlive = stored["keepAlive"_L1].toBool(service.keepAlive);
        service.badgeFromTitle = stored["badgeFromTitle"_L1].toBool(service.badgeFromTitle);
        service.zoom = stored["zoom"_L1].toDouble(service.zoom);
        service.userAgent = stored["userAgent"_L1].toString();
        const QJsonObject notifications = stored["notifications"_L1].toObject();
        service.notifications.desktopEnabled = notifications["desktop"_L1].toBool(true);
        service.notifications.badgeEnabled = notifications["badge"_L1].toBool(true);
        service.toldOfSleep = stored["toldOfSleep"_L1].toBool(service.toldOfSleep);
        service.shortChecks = stored["shortChecks"_L1].toBool(service.shortChecks);
        raw.services.append(service);
    }
    const QJsonArray programs = json["programs"_L1].toArray();
    for (const QJsonValue& entry : programs)
    {
        const QJsonObject stored = entry.toObject();
        raw.programs.append({ stored["key"_L1].toString(), stored["place"_L1].toInt(int(services.size())) });
    }
    const QJsonArray folders = json["folders"_L1].toArray();
    for (const QJsonValue& entry : folders)
    {
        const QJsonObject stored = entry.toObject();
        Folder folder { stored["id"_L1].toString(), stored["name"_L1].toString(), stored["isOpen"_L1].toBool(), {} };
        const QJsonArray apps = stored["apps"_L1].toArray();
        for (const QJsonValue& app : apps) { folder.apps.append(app.toString().trimmed()); }
        raw.folders.append(folder);
    }
    raw.settings = settingsFromJson(json["settings"_L1].toObject());
    raw.mainWindow = placementFromJson(json["mainWindow"_L1].toObject(), "maximized"_L1);
    raw.permissions = permissionsFromJson(json["permissions"_L1].toObject());
    return normalized(raw, nullptr);
}

QJsonObject configToJson(const HubConfig& config)
{
    QJsonArray services;
    for (const Service& service : config.services) { services.append(serviceToJson(service)); }
    QJsonArray programs;
    for (const ProgramEntry& program : config.programs) { programs.append(QJsonObject { { "key"_L1, program.key }, { "place"_L1, program.place } }); }
    QJsonArray folders;
    for (const Folder& folder : config.folders)
    {
        folders.append(QJsonObject { { "id"_L1, folder.id }, { "name"_L1, folder.name }, { "isOpen"_L1, folder.isOpen },
                                     { "apps"_L1, QJsonArray::fromStringList(folder.apps) } });
    }

    const Settings& settings = config.settings;
    const auto corner = std::ranges::find(CornerNames, settings.dockCorner, &CornerName::corner);
    QJsonObject json {
        { FormatVersion, OurFormat },
        { "services"_L1, services },
        { "programs"_L1, programs },
        { "folders"_L1, folders },
        { "settings"_L1, QJsonObject {
            { "activeServiceId"_L1, settings.activeServiceId },
            { "notificationsEnabled"_L1, settings.notificationsEnabled },
            { "memorySaver"_L1, settings.memorySaver },
            { "sleepAfterMinutes"_L1, settings.sleepAfterMinutes },
            { "slowUnusedPages"_L1, settings.slowUnusedPages },
            { "toldOfOpenFolder"_L1, settings.toldOfOpenFolder },
            { "installUpdates"_L1, settings.installUpdates },
            { "lastVersion"_L1, settings.lastVersion },
            { "readyUpdate"_L1, settings.readyUpdate },
            { "triedUpdate"_L1, settings.triedUpdate },
            { "alteredUpdate"_L1, settings.alteredUpdate },
            { "sidebarCollapsed"_L1, settings.sidebarCollapsed },
            { "windowMode"_L1, settings.windowMode == WindowMode::Dock ? "dock"_L1 : "full"_L1 },
            { "dockCorner"_L1, corner->name },
            { "dockHeight"_L1, settings.dockHeight },
            { "bubbleSize"_L1, QJsonObject { { "width"_L1, settings.bubbleSize.width() },
                                             { "height"_L1, settings.bubbleSize.height() } } },
            { "closeToTray"_L1, settings.closeToTray },
            { "launchAtLogin"_L1, settings.launchAtLogin },
            { "startMinimized"_L1, settings.startMinimized },
            { "askWhereToSave"_L1, settings.askWhereToSave },
            { "theme"_L1, settings.theme },
            { "appearance"_L1, std::ranges::find(AppearanceNames, settings.appearance, &AppearanceName::appearance)->name },
            { "systemTitleBar"_L1, settings.systemTitleBar },
            { "dockScreen"_L1, QJsonObject { { "name"_L1, settings.dockScreen.name }, { "monitor"_L1, settings.dockScreen.monitor } } },
        } },
        { "permissions"_L1, permissionsToJson(config.permissions) },
    };
    if (config.mainWindow)
    {
        const QRect& bounds = config.mainWindow->bounds;
        json.insert("mainWindow"_L1, QJsonObject { { "x"_L1, bounds.x() }, { "y"_L1, bounds.y() },
                                                   { "width"_L1, bounds.width() }, { "height"_L1, bounds.height() },
                                                   { "maximized"_L1, config.mainWindow->maximized } });
    }
    return json;
}

HubConfig configFromElectron(const QJsonObject& json, const QString& iconsFrom, const QString& iconsTo)
{
    struct OldIcon
    {
        QString source;
        QString key;
    };
    const double version = json["configVersion"_L1].toDouble(1);
    HubConfig raw;
    QHash<QString, OldIcon> oldIcons;
    QHash<QString, QString> adopted; // Hand-made app -> the built-in that takes its place.
    const QJsonArray services = json["services"_L1].toArray();
    for (const QJsonValue& entry : services)
    {
        // sessionPartition and useDefaultSession are left out on purpose: profileOf() decides here.
        const QJsonObject stored = entry.toObject();
        QString id = stored["id"_L1].toString().trimmed();
        if (id.isEmpty() || oldIcons.contains(id) || adopted.contains(id)) { continue; }
        if (!builtInById(id))
        {
            // The first one only. A second calendar is probably another account, which needs a profile of its own.
            const QString builtIn = builtInForAddress(addressFrom(stored["url"_L1], QUrl()));
            if (!builtIn.isEmpty() && !oldIcons.contains(builtIn))
            {
                adopted.insert(id, builtIn);
                id = builtIn;
            }
        }
        Service service = blankService(id);
        service.name = stored["name"_L1].toString(service.name);
        service.url = addressFrom(stored["url"_L1], service.url);
        service.enabled = stored["isEnabled"_L1].toBool(service.enabled);
        service.keepAlive = stored["keepAliveInBackground"_L1].toBool(service.keepAlive);
        service.badgeFromTitle = stored["supportsBadgeDetection"_L1].toBool(service.badgeFromTitle);
        service.zoom = stored["zoomFactor"_L1].toDouble(service.zoom);
        service.userAgent = stored["userAgent"_L1].toString();
        const QJsonObject notifications = stored["notificationSettings"_L1].toObject();
        service.notifications.badgeEnabled = notifications["badgeEnabled"_L1].toBool(true);
        // In version 1, "off" only hid Comms Hub's extra copy and the page's own toast still showed, unless capture was
        // off as well. Such an app keeps its notifications.
        const bool pageStillShowed = version < 2 && notifications["captureWebNotifications"_L1].toBool(true);
        service.notifications.desktopEnabled = notifications["desktopEnabled"_L1].toBool(true) || pageStillShowed;
        raw.services.append(service);
        oldIcons.insert(id, { stored["iconSource"_L1].toString().trimmed(), stored["iconKey"_L1].toString().trimmed() });
    }

    const QJsonObject ui = json["ui"_L1].toObject();
    raw.settings = settingsFromJson(ui);
    raw.settings.memorySaver = ui["memorySaverEnabled"_L1].toBool(true);
    raw.settings.sleepAfterMinutes = roundedWithin(ui["memorySaverTimeoutMinutes"_L1].toDouble(0), 0, 1000, 0);
    raw.settings.askWhereToSave = ui["askWhereToSaveDownloads"_L1].toBool(false);
    raw.settings.launchAtLogin = false; // The old app may still be registered, and then both would start.
    raw.mainWindow = placementFromJson(json["mainWindowState"_L1].toObject(), "isMaximized"_L1);
    raw.permissions = permissionsFromJson(json["permissionDecisions"_L1].toObject());
    for (const auto& [old, builtIn] : std::as_const(adopted).asKeyValueRange())
    {
        if (raw.permissions.contains(old)) { raw.permissions.insert(builtIn, raw.permissions.take(old)); }
        if (raw.settings.activeServiceId == old) { raw.settings.activeServiceId = builtIn; }
    }

    QHash<QString, QString> renamed;
    HubConfig config = normalized(raw, nullptr, &renamed);
    // Only now, so pictures of dropped entries are never written.
    for (Service& service : config.services)
    {
        const OldIcon old = oldIcons.value(renamed.key(service.id, service.id));
        const QString icon = importIcon(service, old.source, old.key, iconsFrom, iconsTo);
        // The globe was only a stand-in for an app that now has an icon.
        const bool standIn = service.builtIn && icon == libraryIcon(u"globe"_s) && adopted.values().contains(service.id);
        if (!icon.isEmpty() && !standIn) { service.icon = icon; }

        // Someone who used the old app without these gets them hidden, not two more pages to load.
        const bool isNew = service.id == "calendar"_L1 || service.id == "tasks"_L1;
        if (isNew && !oldIcons.isEmpty() && !oldIcons.contains(service.id)) { service.enabled = false; }
    }
    return config;
}

ConfigStore::ConfigStore(QString folder, QString electronFolder, QObject* parent)
    : QObject(parent), m_folder(std::move(folder)), m_electronFolder(std::move(electronFolder))
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(SaveDelayMs);
    connect(&m_saveTimer, &QTimer::timeout, this, &ConfigStore::flush);
}

ConfigStore::~ConfigStore()
{
    const QSignalBlocker quiet(this); // Nobody should hear from a store that is going away.
    flush();
}

ConfigStore::Import ConfigStore::importElectron()
{
    if (m_electronFolder.isEmpty()) { return Import::Missing; }
    const QDir old(m_electronFolder);
    QByteArray bytes;
    const ReadResult result = readCapped(old.filePath(u"comms-app-config.json"_s), MaxImportBytes, bytes);
    if (result == ReadResult::Missing) { return Import::Missing; }
    const auto json = result == ReadResult::Ok ? parseSettings(bytes, { "ui"_L1, "permissionDecisions"_L1 }) : std::nullopt;
    if (!json) { return Import::Unreadable; }
    m_config = configFromElectron(*json, old.filePath(u"icons"_s), iconsFolder());
    m_imported = true;
    return Import::Done;
}

Settings savedSettings(const QString& folder)
{
    // The two files that load() takes them from, in its order.
    for (const QString& name : { u"hub-config.json"_s, u"hub-config.good.json"_s })
    {
        QByteArray bytes;
        if (readCapped(QDir(folder).filePath(name), MaxSettingsBytes, bytes) != ReadResult::Ok) { continue; }
        const auto json = parseSettings(bytes, { "settings"_L1, "permissions"_L1, "mainWindow"_L1 });
        if (json) { return settingsFromJson((*json)["settings"_L1].toObject()); }
    }
    return {};
}

void ConfigStore::saveSoon()
{
    if (m_keepFile) { return; }
    m_dirty = true;
    // Left alone while it runs: a stream of changes must not push the save back for ever.
    if (!m_saveTimer.isActive()) { m_saveTimer.start(); }
}

void ConfigStore::adopt(const QJsonObject& json)
{
    m_config = configFromJson(json);
    if (!json.value(ImportPending).toBool()) { return; }
    // Quiet from the second time on: the user was told, and a file that is damaged for good stays damaged.
    const std::optional<WindowPlacement> place = m_config.mainWindow;
    m_importPending = importElectron() == Import::Unreadable;
    if (m_importPending) { return; }
    if (place) { m_config.mainWindow = place; }
    saveSoon();
}

void ConfigStore::noteGoodIcons()
{
    m_goodIcons.clear();
    for (const Service& service : std::as_const(m_config.services)) { m_goodIcons.insert(service.icon.toLower()); }
}

/**
 * Three files. hub-config.json is the one in use, and every write replaces it as a whole. hub-config.good.json is what the
 * last good start has read; it stands in when the first is damaged or gone, so a crash between any two steps here costs
 * nothing. What the user takes back goes from it at once, see flush(). hub-config.v2.json, and so on, is what a newer Comms
 * Hub had written before this one wrote over it.
 */
void ConfigStore::load()
{
    flush();
    m_problem.clear();
    m_imported = false;
    m_importPending = false;
    m_config = defaultConfig();
    m_keepFile = false;
    m_goodIsOld = false;
    m_goodIcons.clear();

    const QDir folder(m_folder);
    const QString path = folder.filePath(u"hub-config.json"_s);
    const QString goodPath = folder.filePath(u"hub-config.good.json"_s);
    QByteArray bytes;
    // Without the folder, "no such file" could also mean that a network drive is away.
    const ReadResult result = ensurePrivateFolder(m_folder) ? readCapped(path, MaxSettingsBytes, bytes) : ReadResult::Failed;
    if (result == ReadResult::Ok)
    {
        if (const auto json = parseSettings(bytes, { "settings"_L1, "permissions"_L1, "mainWindow"_L1 }))
        {
            // A file without apps is not one of ours, however well it reads. Without room for the copy the older one stays.
            if (json->contains("services"_L1)) { keepCopy(goodPath, bytes); }
            if (const int format = json->value(FormatVersion).toInt(); format > OurFormat)
            {
                const QString name = u"hub-config.v%1.json"_s.arg(format);
                m_keepFile = !keepCopy(folder.filePath(name), bytes);
                m_problem = m_keepFile
                    ? u"The settings are from a newer Comms Hub, and no copy of them could be made. Changes will not be saved, so that nothing is lost."_s
                    : u"The settings are from a newer Comms Hub. This version leaves out what it does not know. A copy was kept as %1."_s.arg(name);
            }
            adopt(*json);
            noteGoodIcons();
            removeInterruptedWrites(folder);
            return;
        }
    }

    QByteArray goodBytes;
    const ReadResult goodResult = readCapped(goodPath, MaxSettingsBytes, goodBytes);
    const auto good = goodResult == ReadResult::Ok ? parseSettings(goodBytes, { "settings"_L1, "permissions"_L1, "mainWindow"_L1 }) : std::nullopt;
    if (result == ReadResult::Missing && good)
    {
        m_problem = u"The settings file was gone, so Comms Hub went back to the settings of the last good start."_s;
    }
    else if (result == ReadResult::Missing && goodResult != ReadResult::Failed)
    {
        if (importElectron() == Import::Unreadable)
        {
            m_importPending = true;
            m_problem = u"The settings of the previous Comms Hub could not be read, so nothing was carried over. The next start tries again."_s;
        }
    }
    else
    {
        // Nor is anything saved while the good copy can't be read: the next start would take what is saved now for good.
        const bool waits = result == ReadResult::Failed || (!good && goodResult == ReadResult::Failed);
        const QString kept = waits ? QString() : moveAside(path);
        m_keepFile = kept.isEmpty();
        const QString used = good ? u"the settings of the last good start"_s : u"the defaults"_s;
        m_problem = m_keepFile
            ? u"Comms Hub could not read its settings file. It uses %1 for now and will not save changes "
               "until it can read the file at the next start."_s.arg(used)
            : u"The settings file was damaged, so Comms Hub started with %1. The old file was kept as %2."_s.arg(used, kept);
    }
    if (good)
    {
        adopt(*good);
        // It may be older than a "Reset" or a "Block" that was only in the file that is lost.
        forgetAllowed(m_config.permissions);
    }
    saveSoon();
}

void ConfigStore::update(const std::function<void(HubConfig&)>& edit)
{
    // The built-in apps are always listed, so an empty list means load() has not run. Saving now would lose the file.
    if (m_config.services.isEmpty()) { load(); }

    HubConfig next = m_config;
    edit(next);
    next = normalized(next, &m_config);
    if (next == m_config) { return; }
    // An import replaces everything, so it is off once the user has set up anything here.
    if (m_importPending) { m_importPending = sameSetUp(next, m_config); }
    m_goodIsOld = m_goodIsOld || takesBack(m_config, next);
    m_config = std::move(next);
    saveSoon();
    emit changed();
}

bool ConfigStore::flush()
{
    m_saveTimer.stop();
    if (!m_dirty) { return true; }

    QString error;
    const QString path = QDir(m_folder).filePath(u"hub-config.json"_s);
    QJsonObject json = configToJson(m_config);
    if (m_importPending) { json.insert(ImportPending, true); }
    const QByteArray bytes = QJsonDocument(json).toJson();
    if (ensurePrivateFolder(m_folder) && writePrivately(path, bytes, error))
    {
        m_dirty = false;
        // Second, so that one of the two is whole at any time.
        const QString goodPath = QDir(m_folder).filePath(u"hub-config.good.json"_s);
        if (m_goodIsOld && (!QFile::exists(goodPath) || keepCopy(goodPath, bytes)))
        {
            m_goodIsOld = false;
            noteGoodIcons();
        }
        m_saveTimer.setInterval(SaveDelayMs);
        return true;
    }

    // Retried more and more slowly. The interval also tells whether the user has been told already.
    const bool firstFailure = m_saveTimer.interval() == SaveDelayMs;
    m_saveTimer.start(firstFailure ? FirstRetryMs : std::min(LongestRetryMs, m_saveTimer.interval() * 2));
    if (firstFailure) { emit saveFailed(u"Comms Hub could not save %1 and will keep trying. %2"_s.arg(QDir::toNativeSeparators(path), error)); }
    return false;
}

QString ConfigStore::iconsFolder() const
{
    return QDir(m_folder).filePath(u"icons"_s);
}

QString ConfigStore::adoptIcon(const QString& pickedFile, QString* error)
{
    QString problem = unreadablePicture();
    QString name;
    QByteArray bytes;
    const ReadResult result = readCapped(pickedFile, MaxIconBytes, bytes);
    if (result == ReadResult::Ok) { name = storeIcon(bytes, iconsFolder(), problem); }
    if (result == ReadResult::TooLarge) { problem = u"Choose a picture smaller than 2 MB."_s; }
    if (error) { *error = problem; }
    return name;
}

void ConfigStore::removeUnusedIcons()
{
    // While the settings on disk are not the ones in memory, a picture that looks unused may still be needed.
    if (!m_problem.isEmpty() || m_config.services.isEmpty() || !flush()) { return; }

    QSet<QString> used = m_goodIcons;
    for (const Service& service : std::as_const(m_config.services)) { used.insert(service.icon.toLower()); }
    // Only names storeIcon() makes, and what an interrupted save leaves behind ("<name>.png.AbCdEf").
    static const QRegularExpression ours(QRegularExpression::anchoredPattern(u"[0-9a-f-]{36}\\.png(?:\\.[A-Za-z]{6})?"_s));
    QDir folder(iconsFolder());
    const QStringList names = folder.entryList(QDir::Files);
    for (const QString& name : names)
    {
        if (ours.match(name).hasMatch() && !used.contains(name.toLower())) { folder.remove(name); }
    }
}

} // namespace hub
