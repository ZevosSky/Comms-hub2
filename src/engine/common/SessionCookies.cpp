/**
 * @file SessionCookies.cpp
 * @brief See SessionCookies.h. Reads JSON itself: Qt's reader would leave copies of the keys in memory.
 */
#include "engine/common/SessionCookies.h"

#include <algorithm>

namespace hub
{

namespace
{

using Text = std::u16string_view;

constexpr std::size_t None = Text::npos;
/** A browser takes 4096 characters for name and value, and any of them may be written as six. */
constexpr std::size_t MaxCookieCharacters = 32 * 1024;
/** "invalid" is reserved: no such host can exist, so none ever gets our cookie. */
constexpr Text OurHost = u"here.comms-hub.invalid";

std::size_t skipSpace(Text json, std::size_t at)
{
    return std::min(json.find_first_not_of(u" \t\r\n", at), json.size());
}

/** Where the text that begins with the quotation mark at `at` ends. None: it does not. */
std::size_t endOfString(Text json, std::size_t at)
{
    for (++at; at < json.size(); ++at)
    {
        if (json[at] == u'\\') { ++at; }
        else if (json[at] == u'"') { return at + 1; }
    }
    return None;
}

std::size_t endOfValue(Text json, std::size_t at)
{
    if (at >= json.size()) { return None; }
    if (json[at] == u'"') { return endOfString(json, at); }
    if (json[at] != u'{' && json[at] != u'[')
    {
        const std::size_t end = json.find_first_of(u",:]} \t\r\n", at);
        return end == at ? None : end;
    }
    for (int depth = 0; at < json.size();)
    {
        const char16_t letter = json[at];
        if (letter == u'"')
        {
            at = endOfString(json, at);
            if (at == None) { return None; }
            continue;
        }
        ++at;
        if (letter == u'{' || letter == u'[') { ++depth; }
        else if ((letter == u'}' || letter == u']') && --depth == 0) { return at; }
    }
    return None;
}

/** Calls each(key, value) for the parts of an object, and with an empty key for those of a list. False: it is neither. */
template <class Each>
bool forEachPart(Text json, Each each)
{
    std::size_t at = skipSpace(json, 0);
    if (at >= json.size() || (json[at] != u'{' && json[at] != u'[')) { return false; }
    const bool isObject = json[at] == u'{';
    const char16_t last = isObject ? u'}' : u']';
    at = skipSpace(json, at + 1);
    if (at < json.size() && json[at] == last) { return true; }
    for (;;)
    {
        Text key;
        if (isObject)
        {
            const std::size_t end = at < json.size() && json[at] == u'"' ? endOfString(json, at) : None;
            if (end == None) { return false; }
            key = json.substr(at + 1, end - at - 2);
            at = skipSpace(json, end);
            if (at >= json.size() || json[at] != u':') { return false; }
            at = skipSpace(json, at + 1);
        }
        const std::size_t end = endOfValue(json, at);
        if (end == None) { return false; }
        each(key, json.substr(at, end - at));
        at = skipSpace(json, end);
        if (at >= json.size()) { return false; }
        if (json[at] == last) { return true; }
        if (json[at] != u',') { return false; }
        at = skipSpace(json, at + 1);
    }
}

/** As it is written, so a text comes with its quotation marks. Empty: there is none. */
Text part(Text object, Text key)
{
    Text found;
    forEachPart(object, [&](Text name, Text value) { if (name == key) { found = value; } });
    return found;
}

/** Without quotation marks. Empty also when it needs more than letters that every reader takes for what they are. */
Text plainDomain(Text cookie)
{
    const Text domain = part(cookie, u"domain");
    if (domain.size() < 3 || domain.front() != u'"') { return {}; }
    const Text inside = domain.substr(1, domain.size() - 2);
    const bool plain = std::ranges::all_of(inside, [](char16_t c)
    {
        return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9') || Text(u".-_:[]").find(c) != None;
    });
    return plain && inside != u"." ? inside : Text {};
}

Text withoutDot(Text domain)
{
    return domain.starts_with(u'.') ? domain.substr(1) : domain;
}

bool canComeBack(Text cookie)
{
    // An opaque partition belongs to a page that is gone, and no address names it.
    return cookie.size() <= MaxCookieCharacters && part(cookie, u"partitionKeyOpaque") != u"true" && !plainDomain(cookie).empty()
        && part(cookie, u"name").starts_with(u'"') && part(cookie, u"value").starts_with(u'"') && part(cookie, u"path").starts_with(u'"');
}

bool isSamePlace(Text one, Text other)
{
    return part(one, u"name") == part(other, u"name") && part(one, u"path") == part(other, u"path")
        && withoutDot(plainDomain(one)) == withoutDot(plainDomain(other));
}

void append(SecretText& to, Text key, Text value)
{
    if (value.empty()) { return; }
    if (to.back() != u'{') { to += u','; }
    to.append(u"\"").append(key).append(u"\":").append(value);
}

void appendToSet(SecretText& to, Text cookie)
{
    to += u'{';
    for (const Text key : { Text(u"name"), Text(u"value"), Text(u"path"), Text(u"secure"), Text(u"httpOnly"), Text(u"sameSite"),
                            Text(u"priority"), Text(u"sourceScheme"), Text(u"sourcePort"), Text(u"partitionKey") })
    {
        append(to, key, part(cookie, key));
    }
    const Text domain = plainDomain(cookie);
    if (domain.starts_with(u'.')) { append(to, u"domain", part(cookie, u"domain")); }
    else
    {
        // With "domain" it would be sent to every host below it. A cookie set by https counts as secure from then on.
        const Text scheme = part(cookie, u"secure") == u"true" ? Text(u"https://") : Text(u"http://");
        to.append(u",\"url\":\"").append(scheme).append(domain).append(u"/\"");
    }
    to += u'}';
}

} // namespace

std::optional<SessionCookies> SessionCookies::from(std::u16string_view answer)
{
    SessionCookies found;
    std::size_t characters = 0;
    const bool isList = forEachPart(part(answer, u"cookies"), [&](Text, Text cookie)
    {
        if (part(cookie, u"session") != u"true" || !canComeBack(cookie)) { return; }
        if (plainDomain(cookie) == OurHost)
        {
            found.m_hasOurs = true;
            return;
        }
        if (found.m_cookies.size() >= MaxCount || characters + cookie.size() > MaxCharacters) { return; }
        characters += cookie.size();
        found.m_cookies.emplace_back(cookie);
    });
    if (!isList) { return std::nullopt; }
    return found;
}

SessionCookies SessionCookies::ours()
{
    SessionCookies alone;
    alone.m_hasOurs = true;
    return alone;
}

SecretText SessionCookies::toFindOurs()
{
    return SecretText(u"{\"urls\":[\"https://").append(OurHost).append(u"/\"]}");
}

SecretText SessionCookies::answer() const
{
    SecretText text(u"{\"cookies\":[");
    if (m_hasOurs)
    {
        text.append(u"{\"name\":\"here\",\"value\":\"1\",\"domain\":\"").append(OurHost).append(u"\",\"path\":\"/\",\"session\":true}");
    }
    for (const SecretText& cookie : m_cookies)
    {
        if (text.back() != u'[') { text += u','; }
        text += cookie;
    }
    text += u"]}";
    return text;
}

SecretText SessionCookies::toSet() const
{
    SecretText text(u"{\"cookies\":[");
    for (const SecretText& cookie : m_cookies)
    {
        if (text.back() != u'[') { text += u','; }
        appendToSet(text, cookie);
    }
    if (m_hasOurs)
    {
        if (text.back() != u'[') { text += u','; }
        text.append(u"{\"name\":\"here\",\"value\":\"1\",\"url\":\"https://").append(OurHost)
            .append(u"/\",\"path\":\"/\",\"secure\":true,\"httpOnly\":true}");
    }
    text += u"]}";
    return text;
}

SecretText SessionCookies::toSet(std::size_t index) const
{
    SecretText text(u"{\"cookies\":[");
    appendToSet(text, m_cookies.at(index));
    text += u"]}";
    return text;
}

std::vector<SecretText> SessionCookies::toDelete(const SessionCookies& now) const
{
    std::vector<SecretText> wrong;
    for (const SecretText& cookie : now.m_cookies)
    {
        if (std::ranges::find(m_cookies, cookie) != m_cookies.end()) { continue; }
        if (std::ranges::none_of(m_cookies, [&](const SecretText& ours) { return isSamePlace(cookie, ours); })) { continue; }
        SecretText text(u"{");
        for (const Text key : { Text(u"name"), Text(u"domain"), Text(u"path"), Text(u"partitionKey") }) { append(text, key, part(cookie, key)); }
        text += u'}';
        wrong.push_back(std::move(text));
    }
    return wrong;
}

SessionCookies SessionCookies::missingIn(const SessionCookies& now) const
{
    SessionCookies missing;
    for (const SecretText& cookie : m_cookies)
    {
        const auto isThis = [&cookie](const SecretText& one)
        {
            // One of a frame lies beside that of the page, with the same name.
            return isSamePlace(one, cookie) && part(one, u"partitionKey") == part(cookie, u"partitionKey");
        };
        if (std::ranges::none_of(now.m_cookies, isThis)) { missing.m_cookies.push_back(cookie); }
    }
    return missing;
}

void SessionCookies::add(const SessionCookies& others)
{
    m_cookies.insert(m_cookies.end(), others.m_cookies.cbegin(), others.m_cookies.cend());
    m_hasOurs = m_hasOurs || others.m_hasOurs;
}

// ---------------------------------------------------------------------------------------------------------------- the vault

void SessionVault::put(const QString& profile, const SessionCookies& cookies)
{
    drop(profile);
    if (cookies.isEmpty()) { return; }
    SecretText text = cookies.answer();
    constexpr std::size_t Block = BlockBytes / sizeof(char16_t);
    text.resize((text.size() + Block - 1) / Block * Block, u' ');
    // Rather a sign-in more than keys that lie about.
    if (!m_cipher.lock(text.data(), text.size() * sizeof(char16_t))) { return; }
    m_locked.insert_or_assign(profile, std::move(text));
}

std::optional<SessionCookies> SessionVault::get(const QString& profile) const
{
    const auto kept = m_locked.find(profile);
    if (kept == m_locked.end()) { return std::nullopt; }
    SecretText text = kept->second;
    if (!m_cipher.unlock(text.data(), text.size() * sizeof(char16_t))) { return std::nullopt; }
    return SessionCookies::from(text);
}

} // namespace hub
