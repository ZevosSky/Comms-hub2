/**
 * @file Format.cpp
 * @brief Wording, number formatting and reordering rules of the shell.
 */
#include "ui/Format.h"

#include "core/Badges.h"

#include <algorithm>
#include <cmath>

namespace hub::format
{

namespace
{

QString protectionLabel(Protection protection)
{
    switch (protection)
    {
    case Protection::Capture: return QStringLiteral("in a call or sharing");
    case Protection::Popup: return QStringLiteral("popup open");
    case Protection::Draft: return QStringLiteral("unsent draft");
    case Protection::Media: return QStringLiteral("playing media");
    case Protection::UnloadVeto: return QStringLiteral("unsaved changes");
    case Protection::None:
    case Protection::Active:
    case Protection::KeepAlive: break;
    }
    return {};
}

/** Writes a new visible order back into the full one: hidden ids stay where they are. */
QStringList mergeVisibleOrder(const QVector<ServiceRow>& rows, const QStringList& visible)
{
    QStringList merged;
    merged.reserve(rows.size());
    qsizetype next = 0;
    for (const ServiceRow& row : rows)
    {
        merged.append(row.service.enabled && next < visible.size() ? visible.at(next++) : row.service.id);
    }
    return merged;
}

} // namespace

bool hasReminders(const Service& service)
{
    return service.id == QStringLiteral("calendar") || service.url.host() == QStringLiteral("calendar.google.com");
}

Condition condition(const ServiceRow& row)
{
    if (!row.service.enabled) { return Condition::Hidden; }
    switch (row.state.status)
    {
    case ServiceStatus::Disabled: return Condition::Hidden;
    case ServiceStatus::Unloaded:
    case ServiceStatus::Sleeping: return Condition::Asleep;
    case ServiceStatus::Loading: return Condition::Loading;
    case ServiceStatus::Error: return row.state.offline ? Condition::Offline : Condition::Failed;
    case ServiceStatus::Active:
    case ServiceStatus::Protected:
    case ServiceStatus::Idle: break;
    }
    return row.state.signedOut ? Condition::SignedOut : Condition::Connected;
}

ChipTone tone(Condition condition)
{
    switch (condition)
    {
    case Condition::Connected: return ChipTone::Ok;
    case Condition::Loading:
    case Condition::SignedOut:
    case Condition::Offline: return ChipTone::Warn;
    case Condition::Failed: return ChipTone::Error;
    case Condition::Hidden:
    case Condition::Asleep: break;
    }
    return ChipTone::Muted;
}

QString stateLabel(const ServiceRow& row, const Settings& settings)
{
    switch (condition(row))
    {
    case Condition::Hidden: return QStringLiteral("Hidden on this device");
    case Condition::Failed: return QStringLiteral("Load failed");
    case Condition::Offline: return QStringLiteral("Offline — retrying");
    case Condition::SignedOut: return QStringLiteral("Signed out");
    case Condition::Loading: return QStringLiteral("Loading…");
    case Condition::Asleep:
        if (row.state.signedOut) { return QStringLiteral("Signed out"); }
        if (row.state.manuallySlept) { return QStringLiteral("Asleep (put to sleep)"); }
        return row.state.status == ServiceStatus::Unloaded ? QStringLiteral("Not loaded yet") : QStringLiteral("Sleeping");
    case Condition::Connected: break;
    }
    if (row.state.status == ServiceStatus::Active) { return QStringLiteral("Open now"); }
    const QString reason = protectionLabel(row.state.protection);
    if (!reason.isEmpty()) { return QStringLiteral("Kept awake: %1").arg(reason); }
    if (row.service.keepAlive) { return QStringLiteral("Kept alive"); }
    if (!settings.memorySaver) { return QStringLiteral("Kept loaded"); }
    return QStringLiteral("Sleeps after %1 min").arg(settings.sleepAfterMinutes);
}

QString describeBadge(const ServiceRow& row)
{
    if (row.badge <= 0) { return {}; }
    const QString count = badges::format(row.badge);
    if (!row.badgeIsAlerts) { return QStringLiteral("%1 unread").arg(count); }
    return row.badge == 1 ? QStringLiteral("%1 new alert").arg(count) : QStringLiteral("%1 new alerts").arg(count);
}

QString describe(const ServiceRow& row, bool isActive)
{
    QStringList parts;
    QString suffix;
    const QString badge = describeBadge(row);
    if (!badge.isEmpty()) { parts.append(badge); }
    // Waking a signed-out app leads to its sign-in page, so that is what the user needs to know about it.
    const bool signedOutAsleep = condition(row) == Condition::Asleep && row.state.signedOut;
    switch (signedOutAsleep ? Condition::SignedOut : condition(row))
    {
    case Condition::Asleep:
    {
        const bool neverLoaded = row.state.status == ServiceStatus::Unloaded && !row.state.manuallySlept;
        parts.append((neverLoaded ? QStringLiteral("not loaded")
                      : row.state.manuallySlept ? QStringLiteral("put to sleep")
                                                : QStringLiteral("sleeping"))
                     + (hasReminders(row.service) ? QStringLiteral(" (alerts and reminders paused)") : QStringLiteral(" (alerts paused)")));
        if (!isActive) { suffix = neverLoaded ? QStringLiteral(" Click to load.") : QStringLiteral(" Click to wake."); }
        break;
    }
    case Condition::Loading: parts.append(QStringLiteral("loading…")); break;
    case Condition::Failed:
        parts.append(QStringLiteral("failed to load"));
        suffix = QStringLiteral(" Click to open and retry.");
        break;
    case Condition::Offline:
        parts.append(QStringLiteral("offline, retrying"));
        suffix = QStringLiteral(" Click to open and retry.");
        break;
    case Condition::SignedOut:
        parts.append(QStringLiteral("signed out (no alerts)"));
        if (!isActive) { suffix = QStringLiteral(" Click to sign in."); }
        break;
    case Condition::Hidden:
    case Condition::Connected: break;
    }
    // Joined, not chained arg() calls: a name containing "%1" must stay a name.
    const QString name = singleLine(row.service.name);
    const QString head = parts.isEmpty() ? name : name + QStringLiteral(" — ") + parts.join(QStringLiteral(", "));
    return suffix.isEmpty() ? head : head + u'.' + suffix;
}

QString memory(qint64 bytes)
{
    if (bytes < 0) { return QStringLiteral("—"); }
    const double megabytes = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (megabytes < 1024.0) { return QStringLiteral("%1 MB").arg(std::lround(megabytes)); }
    const double gigabytes = megabytes / 1024.0;
    return QStringLiteral("%1 GB").arg(gigabytes, 0, 'f', gigabytes >= 10.0 ? 0 : 1);
}

double stepZoom(double factor, int direction)
{
    const double next = std::round((factor + direction * 0.1) * 100.0) / 100.0;
    return std::clamp(next, ZoomMinimum, ZoomMaximum);
}

QString singleLine(const QString& text, int limit)
{
    QString result;
    result.reserve(std::min<qsizetype>(text.size(), limit));
    bool pendingSpace = false;
    for (const QChar character : text)
    {
        if (result.size() >= limit) { break; }
        const char16_t code = character.unicode();
        const bool bidi = (code >= 0x202a && code <= 0x202e) || (code >= 0x2066 && code <= 0x2069)
            || code == 0x200e || code == 0x200f || code == 0x061c;
        if (bidi) { continue; }
        if (character.isSpace() || character.category() == QChar::Other_Control)
        {
            pendingSpace = !result.isEmpty();
            continue;
        }
        if (pendingSpace) { result.append(u' '); }
        pendingSpace = false;
        result.append(character);
    }
    // Cutting between the halves of a surrogate pair would leave an invalid string.
    if (!result.isEmpty() && result.back().isHighSurrogate()) { result.chop(1); }
    return result;
}

QString menuText(const QString& text)
{
    return singleLine(text).replace(u'&', QStringLiteral("&&"));
}

QString toolTip(const QString& text)
{
    // Escaping alone would show "&amp;" literally whenever Qt decides the text is plain, so the kind is forced
    // for the only texts that could be taken for markup.
    const QString line = singleLine(text);
    return line.contains(u'<') ? QStringLiteral("<span>") + line.toHtmlEscaped() + QStringLiteral("</span>") : line;
}

QString shortHost(const QUrl& url, int limit)
{
    const QString host = url.host(QUrl::FullyEncoded);
    return host.size() > limit ? QStringLiteral("…") + host.right(limit - 1) : host;
}

QStringList enabledIds(const QVector<ServiceRow>& rows)
{
    QStringList ids;
    for (const ServiceRow& row : rows) { if (row.service.enabled) { ids.append(row.service.id); } }
    return ids;
}

std::optional<QStringList> moveAmongVisible(const QVector<ServiceRow>& rows, const QString& id, int direction)
{
    QStringList visible = enabledIds(rows);
    const qsizetype index = visible.indexOf(id);
    const qsizetype target = index + direction;
    if (index < 0 || target < 0 || target >= visible.size()) { return std::nullopt; }
    visible.swapItemsAt(index, target);
    return mergeVisibleOrder(rows, visible);
}

std::optional<QStringList> dropAmongVisible(const QVector<ServiceRow>& rows, const QString& id, int index)
{
    QStringList visible = enabledIds(rows);
    const qsizetype from = visible.indexOf(id);
    if (from < 0) { return std::nullopt; }
    const qsizetype to = std::clamp<qsizetype>(index, 0, visible.size() - 1);
    if (to == from) { return std::nullopt; }
    visible.move(from, to);
    return mergeVisibleOrder(rows, visible);
}

} // namespace hub::format
