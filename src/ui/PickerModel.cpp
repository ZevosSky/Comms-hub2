/**
 * @file PickerModel.cpp
 * @brief See PickerModel.h.
 */
#include "ui/PickerModel.h"

#include "core/Catalog.h"
#include "core/Programs.h"
#include "core/UrlPolicy.h"
#include "ui/Format.h"
#include "ui/Words.h"

#include <QRegularExpression>

#include <algorithm>
#include <optional>

namespace hub::picker
{

using namespace Qt::StringLiterals;

namespace
{

constexpr int NameLimit = 80;

/** How well a ready-made app answers what was typed, from nothing to all of it. */
enum class Fit { None, Kind, Inside, Front, Whole };

/** Folded: "WEB.DE" is "web" and "de". */
QStringList wordsOf(const QString& text)
{
    static const QRegularExpression between(u"[^\\p{L}\\p{N}]+"_s);
    return text.toCaseFolded().split(between, Qt::SkipEmptyParts);
}

/** Each typed word begins one of these: "mail" and "pro" find "Proton Mail", "ton" does not. */
bool begins(const QStringList& words, const QStringList& typed)
{
    return !typed.isEmpty() && std::ranges::all_of(typed, [&](const QString& one)
    {
        return std::ranges::any_of(words, [&](const QString& word) { return word.startsWith(one); });
    });
}

/** `typed`: folded, single spaces. */
Fit fitOf(const QString& name, const QString& typed)
{
    const QString whole = name.toCaseFolded();
    if (whole == typed) { return Fit::Whole; }
    if (whole.startsWith(typed)) { return Fit::Front; }
    return begins(wordsOf(name), wordsOf(typed)) ? Fit::Inside : Fit::None;
}

Fit fitOf(const catalog::App& app, const QString& typed)
{
    const Fit byName = fitOf(app.name, typed);
    if (byName >= Fit::Front) { return byName; }
    if (std::ranges::any_of(app.words, [&](QStringView word) { return word == typed; })) { return Fit::Whole; }
    // Half an address: "proton.m".
    if (typed.contains(u'.') && std::ranges::any_of(app.mailboxes, [&](const catalog::Mailbox& mailbox) { return mailbox.domain.startsWith(typed); })) { return Fit::Front; }
    QStringList all = wordsOf(app.name);
    for (const QStringView word : app.words) { all += wordsOf(word.toString()); }
    if (begins(all, wordsOf(typed))) { return Fit::Inside; }
    if (!app.offered || app.isChat || typed.size() < 3) { return Fit::None; }
    all += { u"mail"_s, u"email"_s };                       // What all the others are.
    return begins(all, wordsOf(typed)) ? Fit::Kind : Fit::None;
}

Fit fitOf(const programs::Program& program, const QString& typed)
{
    const Fit byName = fitOf(program.name, typed);
    if (byName >= Fit::Front) { return byName; }
    if (std::ranges::any_of(program.words, [&](QStringView word) { return word == typed; })) { return Fit::Whole; }
    QStringList all = wordsOf(program.name);
    for (const QStringView word : program.words) { all += wordsOf(word.toString()); }
    return begins(all, wordsOf(typed)) ? Fit::Inside : Fit::None;
}

/** Where the mail with this ending is read. `partly`: it is still being typed. */
std::optional<QUrl> mailboxAt(const catalog::App& app, const QString& domain, bool partly)
{
    const auto found = std::ranges::find_if(app.mailboxes, [&](const catalog::Mailbox& mailbox)
    {
        return partly ? mailbox.domain.startsWith(domain) : mailbox.domain == domain;
    });
    if (found == app.mailboxes.end()) { return std::nullopt; }
    return found->front.isEmpty() || partly ? app.address : QUrl(QString(found->front));
}

/** Always one more, with a sign-in of its own: an app that is there already can only be shown again by its own row. */
Row offer(const catalog::App& app, const HubSnapshot& snapshot, const QUrl& address)
{
    Row row { .name = app.name, .spoken = words::fullName(app), .address = address };
    row.picture.icon = u"builtin:"_s + app.key;
    const bool isThere = std::ranges::any_of(snapshot.services, [&](const ServiceRow& other) { return catalog::rowOf(other.service) == &app; });
    if (!isThere) { return row; }
    row.note = u"one more"_s;                               // And not "added": a press does something.
    row.spoken += u", "_s + row.note;
    return row;
}

/** Only once: it has no sign-in of ours, so a second button would do the same. */
Row offer(const programs::Program& program, const HubSnapshot& snapshot)
{
    const bool isThere = std::ranges::any_of(snapshot.programs, [&](const ProgramEntry& entry) { return entry.key == program.key; });
    Row row { .kind = Row::Kind::Program, .name = program.name, .note = isThere ? u"added"_s : u"its own window"_s, .app = programs::idOf(program.key),
              .picture = programs::picture(program) };
    row.spoken = program.name + (isThere ? u", added, opens its own window"_s : u", opens its own window"_s);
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

/** All under one heading: one more for each kind would push the hidden ones out of a low window. */
Group readyMade(const HubSnapshot& snapshot)
{
    Group group { .title = u"Mail and messages"_s };
    for (const catalog::App& app : catalog::all()) { if (app.offered) { group.rows.append(offer(app, snapshot, app.address)); } }
    for (const programs::Program& program : programs::all()) { group.rows.append(offer(program, snapshot)); }
    return group;
}

Group hiddenApps(const HubSnapshot& snapshot)
{
    Group group { .title = u"Hidden"_s, .aside = u"press to show again"_s };
    for (const ServiceRow& row : snapshot.services) { if (!row.service.enabled) { group.rows.append(hiddenApp(row.service, {})); } }
    return group;
}

/** The hidden ones of a ready-made app, then what adds another. */
void append(QVector<Row>& rows, const HubSnapshot& snapshot, const catalog::App& app, const QUrl& address, bool hiddenFirst = true)
{
    if (!hiddenFirst) { rows.append(offer(app, snapshot, address)); }
    for (const ServiceRow& other : snapshot.services)
    {
        if (!other.service.enabled && catalog::rowOf(other.service) == &app) { rows.append(hiddenApp(other.service, u"hidden"_s)); }
    }
    if (hiddenFirst) { rows.append(offer(app, snapshot, address)); }
}

/** By the part of a mail address behind the "@", as far as it is typed. */
QVector<Row> withMailbox(const HubSnapshot& snapshot, const QString& domain)
{
    QVector<Row> rows;
    if (domain.isEmpty()) { return rows; }
    for (const bool partly : { false, true })
    {
        for (const catalog::App& app : catalog::all()) { if (const auto front = mailboxAt(app, domain, partly)) { append(rows, snapshot, app, *front); } }
        if (!rows.isEmpty()) { break; }
    }
    return rows;
}

QVector<Row> withName(const HubSnapshot& snapshot, const QString& name, Fit least)
{
    struct Match { Fit fit; bool isNew; Row row; };
    QVector<Match> matches;
    // First those that are hidden: whoever looks for one of them by its name most likely wants it back.
    for (const ServiceRow& other : snapshot.services)
    {
        if (other.service.enabled) { continue; }
        const catalog::App* const app = catalog::rowOf(other.service);
        const Fit fit = std::max(fitOf(format::singleLine(other.service.name, NameLimit), name), app ? fitOf(*app, name) : Fit::None);
        if (fit >= least) { matches.append({ fit, true, hiddenApp(other.service, u"hidden"_s) }); }
    }
    for (const catalog::App& app : catalog::all())
    {
        const Fit fit = fitOf(app, name);
        if (fit < least) { continue; }
        Row row = offer(app, snapshot, app.address);
        const bool isNew = row.note.isEmpty();
        matches.append({ fit, isNew, std::move(row) });
    }
    for (const programs::Program& program : programs::all())
    {
        if (const Fit fit = fitOf(program, name); fit >= least) { matches.append({ fit, true, offer(program, snapshot) }); }
    }
    std::ranges::stable_sort(matches, [](const Match& a, const Match& b) { return a.fit != b.fit ? a.fit > b.fit : a.isNew && !b.isNew; });
    QVector<Row> rows;
    for (Match& match : matches) { rows.append(std::move(match.row)); }
    return rows;
}

bool isFrontPage(const QUrl& address)
{
    return address.path().size() < 2 && !address.hasQuery() && !address.hasFragment();
}

/** Where the app begins that somebody means by this address. The front page of its host can be one that only tells about it. */
QUrl beginOf(const catalog::App& app, const QUrl& address)
{
    return isFrontPage(address) && address.host() == app.address.host() ? app.address : catalog::homeOf(address);
}

/** What the address of a page says: the ready-made app that lives there, or whose mail addresses end like it. */
QVector<Row> withAddress(const HubSnapshot& snapshot, const QUrl& address)
{
    QVector<Row> rows;
    if (const catalog::App* const app = catalog::forAddress(address))
    {
        // One particular place can only be meant for a new one.
        append(rows, snapshot, *app, beginOf(*app, address), isFrontPage(address));
        return rows;
    }
    // "http://mail.yahoo.com", and "yahoo.com" for one's mail there.
    QUrl safe = address;
    safe.setScheme(u"https"_s);
    const catalog::App* const there = catalog::forAddress(safe);
    if (there) { append(rows, snapshot, *there, beginOf(*there, safe)); }
    const QString host = address.host(QUrl::FullyEncoded).toLower();
    const bool isStart = address.port() < 0 && address.path().size() < 2 && !address.hasQuery();
    for (const catalog::App& app : catalog::all())
    {
        const auto front = isStart ? mailboxAt(app, host.startsWith("www."_L1) ? host.sliced(4) : host, false) : std::nullopt;
        if (front && &app != there) { append(rows, snapshot, app, *front); }
    }
    rows.append(anyApp(address));
    return rows;
}

Row named(const QString& name)
{
    Row row { .kind = Row::Kind::Named, .name = format::singleLine(name, NameLimit), .note = u"its web address comes next"_s };
    row.spoken = row.name + u", "_s + row.note;
    row.picture.name = row.name;
    row.picture.icon = u"builtin:globe"_s;
    return row;
}

void search(Content& content, const HubSnapshot& snapshot, const QString& text)
{
    const QString plain = text.simplified();
    const QString folded = plain.toCaseFolded();
    if (text.contains(u'@') && !text.contains(u'/') && !text.contains(u':'))
    {
        // It can stand within something: "Name <name@example.com>".
        static const QRegularExpression ending(u"^[\\p{L}\\p{N}.-]*"_s);
        const QString domain = ending.match(folded.sliced(folded.lastIndexOf(u'@') + 1)).captured();
        content.found = withMailbox(snapshot, domain);
        // As long as it can still become one, there is nothing to say.
        const qsizetype dot = domain.lastIndexOf(u'.');
        if (content.found.isEmpty() && dot > 0 && dot < domain.size() - 1) { content.answer = words::noMailbox(domain); }
        return;
    }
    // No address has a space in it, but "St. Mary" is a name.
    const bool isWritten = plain.contains(u' ') ? plain.contains("://"_L1) : plain.contains(u'.') || plain.contains(u':') || plain.contains(u'/') || folded == "localhost"_L1;
    if (!isWritten)
    {
        content.found = withName(snapshot, folded, Fit::Kind);
        if (!content.found.isEmpty()) { return; }
        // Never taken for the address of a computer in the house: "whatsapp" would open nothing.
        content.found.append(named(plain));
        content.hint = words::notReadyMade();
        return;
    }
    const url::NormalizedAddress address = url::normalizeServiceAddress(text);
    if (!address.error.isEmpty()) { content.answer = address.error; return; }
    content.found = withAddress(snapshot, address.url);
    // Half an address of a provider's: "proton.m".
    if (content.found.size() == 1 && content.found.front().kind == Row::Kind::Address) { content.found = withName(snapshot, folded, Fit::Front) + content.found; }
    if (content.found.front().kind == Row::Kind::Address) { content.hint = u"Opens this address as an app of its own."_s; }
}

QString heardOf(const Content& content)
{
    if (!content.answer.isEmpty()) { return content.answer; }
    if (content.found.isEmpty()) { return u"No match yet"_s; }
    const Row& first = content.found.front();
    // Neither repeats what was typed: it would be said again at every letter.
    if (first.kind == Row::Kind::Address) { return u"Taken as a web address"_s; }
    if (first.kind == Row::Kind::Named) { return words::notReadyMade() + u" Enter takes it as a name, and the web address comes next."_s; }
    const qsizetype count = content.found.size();
    return first.spoken + (count == 1 ? u", 1 match"_s : u", "_s + QString::number(count) + u" matches"_s);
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
    content.description = QString::number(content.groups.front().rows.size()) + u" ready-made apps below"_s;
    if (Group hidden = hiddenApps(snapshot); !hidden.rows.isEmpty()) { content.groups.append(std::move(hidden)); }
    content.hint = u"Anything else: type or paste its web address above."_s;
    const QString text = typed.trimmed();
    if (text.isEmpty()) { return content; }
    content.searching = true;
    search(content, snapshot, text);
    if (!content.answer.isEmpty()) { content.hint.clear(); }
    content.heard = heardOf(content);
    content.description = content.heard;
    return content;
}

Start start(const Row& row, const HubSnapshot& snapshot)
{
    const catalog::App* app = catalog::forAddress(row.address);
    const QString name = app ? app->name : row.address.isEmpty() ? row.name : nameFrom(row.address);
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
    if (free == name) { return start; }
    const auto inSight = [&](const ServiceRow& other) { return other.service.enabled && other.service.name.compare(name, Qt::CaseInsensitive) == 0; };
    start.nameHint = words::alreadyThere(name, std::ranges::none_of(snapshot.services, inSight));
    return start;
}

} // namespace hub::picker
