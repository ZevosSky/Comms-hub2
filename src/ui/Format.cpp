/**
 * @file Format.cpp
 * @brief See Format.h.
 */
#include "ui/Format.h"

#include "core/Folders.h"
#include "core/Programs.h"

#include <QLocale>
#include <QTextBoundaryFinder>
#include <QTextDocument>

#include <algorithm>
#include <cmath>

namespace hub::format
{

namespace
{

/** With invisible places to break a word that is longer than any line, but never within a letter and its accents. */
QString breakable(const QString& line)
{
    constexpr int Most = 20;
    QTextBoundaryFinder letters(QTextBoundaryFinder::Grapheme, line);
    QString broken;
    int run = 0;
    for (qsizetype from = 0, to; (to = letters.toNextBoundary()) >= 0; from = to)
    {
        run = line.at(from).isSpace() ? 0 : run + 1;
        if (run > Most)
        {
            broken += QChar(0x200b);
            run = 1;
        }
        broken += QStringView(line).mid(from, to - from);
    }
    return broken;
}

/** Everything that has a place in the rail, hidden apps too. */
QStringList fullOrder(const HubSnapshot& snapshot)
{
    QStringList services;
    services.reserve(snapshot.services.size());
    for (const ServiceRow& row : snapshot.services) { services.append(row.service.id); }
    return programs::railOrder(services, snapshot.programs);
}

bool isVisible(const HubSnapshot& snapshot, const QString& id)
{
    const ServiceRow* row = snapshot.find(id);
    return row ? row->service.enabled : programs::byId(id) != nullptr;
}

/** Writes a new visible order back into the full one: hidden ids stay where they are. */
QStringList mergeVisibleOrder(const HubSnapshot& snapshot, const QStringList& visible)
{
    QStringList merged = fullOrder(snapshot);
    qsizetype next = 0;
    for (QString& id : merged) { if (next < visible.size() && isVisible(snapshot, id)) { id = visible.at(next++); } }
    return merged;
}

/** What moves with it: a folder takes its apps along. */
QStringList partsOf(const HubSnapshot& snapshot, const QString& id)
{
    const Folder* const folder = folders::byId(snapshot.folders, id);
    return folder ? folder->apps : QStringList { id };
}

} // namespace

int megabytes(qint64 bytes)
{
    return bytes < 0 ? -1 : int(std::min<qint64>((bytes + 512 * 1024) / (1024 * 1024), 9'999'999));
}

QString count(int number)
{
    return QLocale().toString(number);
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
    // for the only texts that could be taken for markup. "&lt;" is enough for Qt, and then it reads "&#8238;" as well.
    const QString line = breakable(singleLine(text));
    return line.contains(u'<') || Qt::mightBeRichText(line) ? QStringLiteral("<span>") + line.toHtmlEscaped() + QStringLiteral("</span>") : line;
}

QString shortHost(const QUrl& url, int limit)
{
    const QString host = url.host(QUrl::FullyEncoded);
    return host.size() > limit ? QStringLiteral("…") + host.right(limit - 1) : host;
}

QStringList railIds(const HubSnapshot& snapshot)
{
    QStringList ids = fullOrder(snapshot);
    ids.removeIf([&](const QString& id) { return !isVisible(snapshot, id); });
    return ids;
}

std::optional<Arrangement> drop(const HubSnapshot& snapshot, const QString& id, const QString& next, const QString& folder)
{
    const QStringList before = railIds(snapshot);
    const QStringList parts = partsOf(snapshot, id);
    if (!before.contains(parts.first()) || (!next.isEmpty() && !before.contains(next))) { return std::nullopt; }
    // Before itself is where it is: then the next one that stays counts.
    qsizetype at = next.isEmpty() ? before.size() : before.indexOf(next);
    while (parts.contains(before.value(at))) { ++at; }
    QStringList visible = before;
    visible.removeIf([&](const QString& one) { return parts.contains(one); });
    at = at < before.size() ? visible.indexOf(before.at(at)) : visible.size();
    for (const QString& part : parts) { visible.insert(at++, part); }

    QList<Folder> folders = snapshot.folders;
    if (!folders::byId(folders, id))
    {
        for (Folder& one : folders)
        {
            one.apps.removeOne(id);
            if (one.id == folder) { one.apps.append(id); }
        }
    }
    folders = folders::normalized(folders, visible);
    if (visible == before && folders == snapshot.folders) { return std::nullopt; }
    return Arrangement { mergeVisibleOrder(snapshot, visible), folders };
}

std::optional<Arrangement> join(const HubSnapshot& snapshot, const QString& id, const QString& other)
{
    const QStringList visible = railIds(snapshot);
    HubSnapshot with = snapshot;
    const bool isNew = !folders::byId(snapshot.folders, other);
    const QString folder = isNew ? folders::freeId(snapshot.folders) : other;
    if (isNew) { with.folders.append({ .id = folder, .name = {}, .apps = { other } }); }
    return drop(with, id, visible.value(visible.indexOf(partsOf(snapshot, other).last()) + 1), folder);
}

std::optional<QStringList> moveAmongVisible(const HubSnapshot& snapshot, const QString& id, int direction)
{
    const QStringList visible = railIds(snapshot);
    const QStringList parts = partsOf(snapshot, id);
    const Folder* const own = folders::holding(snapshot.folders, id);
    if (!visible.contains(parts.first())) { return std::nullopt; }
    const QString beside = visible.value(visible.indexOf(direction < 0 ? parts.first() : parts.last()) + direction);
    if (beside.isEmpty() || (own && !own->apps.contains(beside))) { return std::nullopt; }
    const Folder* const passed = own ? nullptr : folders::holding(snapshot.folders, beside);
    const QStringList past = passed ? passed->apps : QStringList { beside };
    const auto moved = drop(snapshot, id, direction < 0 ? past.first() : visible.value(visible.indexOf(past.last()) + 1), own ? own->id : QString());
    return moved ? std::optional(moved->ids) : std::nullopt;
}

} // namespace hub::format
