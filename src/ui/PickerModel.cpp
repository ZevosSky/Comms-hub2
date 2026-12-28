/**
 * @file PickerModel.cpp
 * @brief See PickerModel.h.
 */
#include "ui/PickerModel.h"

#include "core/Catalog.h"
#include "core/UrlPolicy.h"
#include "ui/Format.h"
#include "ui/Words.h"

#include <algorithm>

namespace hub::picker
{

using namespace Qt::StringLiterals;

namespace
{

constexpr int NameLimit = 80;

/** How well a name or a word answers what was typed, from nothing to all of it. */
enum class Fit { None, Inside, Front, Whole };

/** Both folded. A part counts from where a word of the name begins: "mail" finds "Proton Mail", "ton" does not. */
Fit fitOf(QStringView name, QStringView typed)
{
    if (name == typed) { return Fit::Whole; }
    if (name.startsWith(typed)) { return Fit::Front; }
    for (qsizetype space = name.indexOf(u' '); space >= 0; space = name.indexOf(u' ', space + 1))
    {
        if (name.sliced(space + 1).startsWith(typed)) { return Fit::Inside; }
    }
    return Fit::None;
}

Fit fitOf(const catalog::App& app, QStringView typed)
{
    Fit best = fitOf(app.name.toCaseFolded(), typed);
    for (const QStringView word : app.words)
    {
        // A name one sees goes before a word one does not see.
        const Fit fit = fitOf(word, typed);
        best = std::max(best, fit == Fit::Front ? Fit::Inside : fit);
    }
    return best;
}

/** Whether this can be the part of a mail address behind the "@", as far as it is typed. */
bool hasMailbox(const catalog::App& app, QStringView domain)
{
    return std::ranges::any_of(app.words, [&](QStringView word) { return word.contains(u'.') && word.startsWith(domain); });
}

Row offer(const catalog::App& app, const HubSnapshot& snapshot, const QUrl& address)
{
    Row row { .name = app.name, .spoken = words::fullName(app), .address = address };
    row.picture.icon = u"builtin:"_s + app.key;
    const Service* hidden = nullptr;
    for (const ServiceRow& other : snapshot.services)
    {
        if (catalog::rowOf(other.service) != &app) { continue; }
        if (other.service.enabled)
        {
            row.note = u"added"_s;
            row.spoken += u", added"_s;
            return row;
        }
        if (!hidden) { hidden = &other.service; }
    }
    if (!hidden) { return row; }
    row.kind = Row::Kind::Hidden;
    row.app = hidden->id;
    row.note = u"hidden"_s;
    row.spoken += u", hidden, shows it again"_s;
    return row;
}

Row hiddenApp(const Service& service, const QString& note)
{
    const QString name = format::singleLine(service.name, NameLimit);
    return { .kind = Row::Kind::Hidden, .name = name, .note = note, .spoken = name + u", hidden, shows it again"_s, .app = service.id, .picture = service };
}

/** A look-alike shows itself in Punycode. */
QString hostOf(const QUrl& address)
{
    const QString port = address.port() < 0 ? QString() : u':' + QString::number(address.port());
    return format::shortHost(address, NameLimit - int(port.size())) + port;
}

/** What an app is called that brings no name of its own. */
QString nameFrom(const QUrl& address)
{
    const QString host = hostOf(address);
    return host.startsWith("www."_L1) ? host.sliced(4) : host;
}

Row anyApp(const QUrl& address)
{
    Row row { .kind = Row::Kind::Address, .name = hostOf(address), .address = address };
    row.spoken = row.name;
    row.picture.name = nameFrom(address);
    row.picture.url = address;
    row.picture.icon = u"builtin:globe"_s;
    return row;
}

Group readyMade(const HubSnapshot& snapshot)
{
    Group group { .title = u"Mail"_s };
    for (const catalog::App& app : catalog::all()) { if (app.offered) { group.rows.append(offer(app, snapshot, app.address)); } }
    return group;
}

Group hiddenApps(const HubSnapshot& snapshot)
{
    Group group { .title = u"Hidden"_s, .aside = u"press to show again"_s };
    for (const ServiceRow& row : snapshot.services) { if (!row.service.enabled) { group.rows.append(hiddenApp(row.service, {})); } }
    return group;
}

QVector<Row> withMailbox(const HubSnapshot& snapshot, const QString& domain)
{
    QVector<Row> rows;
    if (domain.isEmpty()) { return rows; }
    for (const catalog::App& app : catalog::all()) { if (hasMailbox(app, domain)) { rows.append(offer(app, snapshot, app.address)); } }
    return rows;
}

QVector<Row> withName(const HubSnapshot& snapshot, const QString& name)
{
    QVector<std::pair<Fit, Row>> matches;
    for (const catalog::App& app : catalog::all())
    {
        if (const Fit fit = fitOf(app, name); fit != Fit::None) { matches.append({ fit, offer(app, snapshot, app.address) }); }
    }
    for (const ServiceRow& row : snapshot.services)
    {
        const Fit fit = row.service.enabled ? Fit::None : fitOf(format::singleLine(row.service.name, NameLimit).toCaseFolded(), name);
        const bool there = std::ranges::any_of(matches, [&](const auto& match) { return match.second.app == row.service.id; });
        if (fit != Fit::None && !there) { matches.append({ fit, hiddenApp(row.service, u"hidden"_s) }); }
    }
    std::ranges::stable_sort(matches, std::ranges::greater(), &std::pair<Fit, Row>::first);
    QVector<Row> rows;
    for (std::pair<Fit, Row>& match : matches) { rows.append(std::move(match.second)); }
    return rows;
}

void search(Content& content, const HubSnapshot& snapshot, const QString& text)
{
    const QString folded = text.simplified().toCaseFolded();
    if (text.contains(u'@') && !text.contains(u'/') && !text.contains(u':'))
    {
        const QString domain = folded.sliced(folded.lastIndexOf(u'@') + 1);
        content.found = withMailbox(snapshot, domain);
        // As long as it can still become one, there is nothing to say.
        const qsizetype dot = domain.lastIndexOf(u'.');
        if (content.found.isEmpty() && dot > 0 && dot < domain.size() - 1) { content.answer = words::noMailbox(domain); }
        return;
    }
    content.found = withName(snapshot, folded);
    const bool written = text.contains(u'.') || text.contains(u':') || text.contains(u'/') || folded == "localhost"_L1;
    const bool word = std::ranges::none_of(text, [](QChar letter) { return letter.isSpace(); });
    const url::NormalizedAddress address = url::normalizeServiceAddress(text);
    if (address.error.isEmpty() && (written || (word && content.found.isEmpty())))
    {
        if (!written) { content.hint = words::notReadyMade(); } // Perhaps a name on the local network, more likely a name we do not know.
        if (const catalog::App* app = catalog::forAddress(address.url))
        {
            const Row row = offer(*app, snapshot, catalog::homeOf(address.url));
            content.found.removeIf([&](const Row& other) { return other.picture == row.picture || (!row.app.isEmpty() && other.app == row.app); });
            content.found.prepend(row);
        }
        else { content.found.append(anyApp(address.url)); }
    }
    else if (content.found.isEmpty()) { content.answer = written ? address.error : words::notReadyMade(); }
}

QString heardOf(const Content& content)
{
    const qsizetype count = content.found.size();
    if (count == 0) { return content.answer; }
    if (count > 1) { return QString::number(count) + u" matches"_s; }
    return content.found.front().kind == Row::Kind::Address ? u"Taken as a web address"_s : u"1 match"_s;
}

} // namespace

QVector<const Row*> Content::rows() const
{
    QVector<const Row*> all;
    const auto add = [&](const QVector<Row>& rows) { for (const Row& row : rows) { all.append(&row); } };
    if (searching) { add(found); }
    else { for (const Group& group : groups) { add(group.rows); } }
    return all;
}

Content content(const HubSnapshot& snapshot, const QString& typed)
{
    Content content;
    content.groups.append(readyMade(snapshot));
    content.description = QString::number(content.groups.front().rows.size()) + u" ready-made mail apps below"_s;
    if (Group hidden = hiddenApps(snapshot); !hidden.rows.isEmpty()) { content.groups.append(std::move(hidden)); }
    content.hint = u"Anything else: type or paste its web address above."_s;
    const QString text = typed.trimmed();
    if (text.isEmpty()) { return content; }
    content.searching = true;
    search(content, snapshot, text);
    if (!content.answer.isEmpty()) { content.hint.clear(); }
    content.heard = heardOf(content);
    return content;
}

Start start(const Row& row, const HubSnapshot& snapshot)
{
    const catalog::App* app = catalog::forAddress(row.address);
    const QString name = app ? app->name : nameFrom(row.address);
    const auto taken = [&](const QString& wanted)
    {
        return std::ranges::any_of(snapshot.services, [&](const ServiceRow& other) { return other.service.name.compare(wanted, Qt::CaseInsensitive) == 0; });
    };
    QString free = name;
    for (int number = 2; taken(free); ++number) { free = name + u' ' + QString::number(number); }
    Start start;
    start.draft.name = free;
    start.draft.address = row.address.toString(QUrl::FullyEncoded); // A look-alike shows itself here, too.
    start.draft.icon = app ? catalog::iconOf(*app) : u"builtin:globe"_s;
    if (free != name) { start.nameHint = words::alreadyThere(name); }
    return start;
}

} // namespace hub::picker
