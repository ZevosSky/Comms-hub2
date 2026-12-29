/**
 * @file Format.cpp
 * @brief See Format.h.
 */
#include "ui/Format.h"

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

/** Writes a new visible order back into the full one: hidden ids stay where they are. */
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

QStringList mergeVisibleOrder(const HubSnapshot& snapshot, const QStringList& visible)
{
    QStringList merged = fullOrder(snapshot);
    qsizetype next = 0;
    for (QString& id : merged) { if (next < visible.size() && isVisible(snapshot, id)) { id = visible.at(next++); } }
    return merged;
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

std::optional<QStringList> moveAmongVisible(const HubSnapshot& snapshot, const QString& id, int direction)
{
    QStringList visible = railIds(snapshot);
    const qsizetype index = visible.indexOf(id);
    const qsizetype target = index + direction;
    if (index < 0 || target < 0 || target >= visible.size()) { return std::nullopt; }
    visible.swapItemsAt(index, target);
    return mergeVisibleOrder(snapshot, visible);
}

std::optional<QStringList> dropAmongVisible(const HubSnapshot& snapshot, const QString& id, int index)
{
    QStringList visible = railIds(snapshot);
    const qsizetype from = visible.indexOf(id);
    if (from < 0) { return std::nullopt; }
    const qsizetype to = std::clamp<qsizetype>(index, 0, visible.size() - 1);
    if (to == from) { return std::nullopt; }
    visible.move(from, to);
    return mergeVisibleOrder(snapshot, visible);
}

} // namespace hub::format
