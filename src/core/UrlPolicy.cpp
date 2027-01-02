/**
 * @file UrlPolicy.cpp
 * @brief Address rules. Every decision is made on the parsed host, never on text, and anything unclear is refused.
 */
#include "core/UrlPolicy.h"

#include "core/Catalog.h"

#include <QNetworkCookie>
#include <QNetworkCookieJar>
#include <QRegularExpression>

#include <algorithm>
#include <cstddef>
#include <iterator>

namespace hub::url
{

using namespace Qt::StringLiterals;

namespace
{

constexpr qsizetype ServiceAddressLimit = 2048;
constexpr qsizetype ExternalUrlLimit = 8192;
constexpr qsizetype HostLimit = 253;
constexpr qsizetype FileNameLimit = 200;
// Linux limits a name to 255 bytes, not characters. The rest is room for " (12)" and the engine's ".crdownload".
constexpr qsizetype FileNameByteLimit = 230;

/**
 * The Public Suffix List that Qt keeps for its cookie jar. Qt has no public call for it, but validateCookie() refuses
 * a cookie set for a whole suffix, which answers the same question.
 */
class SuffixList final : private QNetworkCookieJar
{
public:
    /** `domain` must be a valid host name. True for "co.uk" and "github.io", false for "example.com". */
    bool contains(const QString& domain) const
    {
        // validateCookie() compares spellings, so the domain is read back from the URL: QUrl may turn punycode into
        // Unicode. The list holds both forms.
        QUrl page;
        page.setHost("comms-hub"_L1 + u'.' + domain);
        const QString host = page.host();
        const qsizetype dot = host.indexOf(u'.');
        if (dot < 0) { return true; } // Not a host after all: as a suffix it can never join two sites.
        QNetworkCookie cookie;
        cookie.setDomain(host.sliced(dot));
        return !validateCookie(cookie, page);
    }

    /** Qt can be built without the list, or to read a system file that is missing. Then no two hosts share a site. */
    bool isUsable() const
    {
        return contains(u"co.uk"_s) && contains(u"github.io"_s) && !contains(u"example.com"_s);
    }
};

bool isWebScheme(const QString& scheme)
{
    return scheme == "https"_L1 || scheme == "http"_L1;
}

int defaultPort(const QString& scheme)
{
    return scheme == "https"_L1 ? 443 : 80;
}

/** The one spelling of a web address: no default port, and "/" for an empty path. */
void canonicaliseWeb(QUrl& url)
{
    if (url.port() == defaultPort(url.scheme())) { url.setPort(-1); }
    if (url.path(QUrl::FullyEncoded).isEmpty()) { url.setPath(u"/"_s); }
}

bool isBidiControl(char32_t c)
{
    return c == 0x061C || c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069);
}

template <std::size_t Count>
bool isOneOf(const QString& text, const QLatin1StringView (&list)[Count])
{
    return std::ranges::any_of(list, [&](QLatin1StringView entry) { return text == entry; });
}

/**
 * Keeps only the header fields RFC 6068 calls safe. "attach" makes some mail programs add a local file. There are helpers that
 * cut the address at every '?' and '&', wherever it stands, so none may be left but those between the fields.
 */
void keepSafeMailFields(QUrl& url)
{
    url.setPath(url.path(QUrl::FullyEncoded).replace(u'&', "%26"_L1), QUrl::StrictMode);
    if (!url.hasQuery()) { return; }
    static constexpr QLatin1StringView safe[] { "to"_L1, "cc"_L1, "bcc"_L1, "subject"_L1, "body"_L1, "in-reply-to"_L1 };
    QStringList fields = url.query(QUrl::FullyEncoded).split(u'&', Qt::SkipEmptyParts);
    fields.removeIf([](const QString& field)
    {
        return !isOneOf(QUrl::fromPercentEncoding(field.section(u'=', 0, 0).toUtf8()).trimmed().toLower(), safe);
    });
    url.setQuery(fields.isEmpty() ? QString() : fields.join(u'&').replace(u'?', "%3F"_L1));
}

/** "ms-word:ofe|u|https://...": the document must be on the web. A file or \\server path would leak the user's logon. */
bool opensWebDocument(const QUrl& officeLink)
{
    const QStringList parts = officeLink.path(QUrl::FullyDecoded).split(u'|');
    const bool local = std::ranges::any_of(parts, [](const QString& part)
    {
        return part.contains(u'\\') || part.startsWith("//"_L1) || part.startsWith("file:"_L1, Qt::CaseInsensitive);
    });
    const qsizetype marker = parts.indexOf("u"_L1, 0, Qt::CaseInsensitive);
    const QString document = parts.value(marker + 1);
    return !local && (document.startsWith("https://"_L1, Qt::CaseInsensitive) || document.startsWith("http://"_L1, Qt::CaseInsensitive));
}

/** The app an address belongs to, for schemes that are known and may be opened after asking. */
QString knownAppFor(const QString& scheme)
{
    struct App { QLatin1StringView scheme; QLatin1StringView name; };
    static constexpr App apps[] {
        { "msteams"_L1, "Microsoft Teams"_L1 },
        { "slack"_L1, "Slack"_L1 },
        { "discord"_L1, "Discord"_L1 },
        { "zoommtg"_L1, "Zoom"_L1 },
        { "zoomus"_L1, "Zoom"_L1 },
        { "tg"_L1, "Telegram"_L1 },
        { "whatsapp"_L1, "WhatsApp"_L1 },
        { "skype"_L1, "Skype"_L1 },
        { "webcal"_L1, "your calendar app"_L1 },
        { "spotify"_L1, "Spotify"_L1 },
        { "ms-word"_L1, "Microsoft Word"_L1 },
        { "ms-excel"_L1, "Microsoft Excel"_L1 },
        { "ms-powerpoint"_L1, "Microsoft PowerPoint"_L1 },
    };
    const auto found = std::ranges::find_if(apps, [&](const App& app) { return scheme == app.scheme; });
    return found == std::end(apps) ? QString() : QString(found->name);
}

/** Schemes the operating system must never be asked to open, even if the user would agree. */
bool isForbiddenScheme(const QString& scheme)
{
    static constexpr QLatin1StringView forbidden[] {
        // Script, and documents that carry their own content.
        "javascript"_L1, "vbscript"_L1, "data"_L1, "blob"_L1, "about"_L1, "filesystem"_L1, "view-source"_L1,
        "chrome"_L1, "chrome-extension"_L1, "devtools"_L1, "qrc"_L1,
        // Windows handlers that run or show local content.
        "file"_L1, "shell"_L1, "search"_L1, "search-ms"_L1, "hcp"_L1, "its"_L1, "mk"_L1, "mhtml"_L1, "res"_L1, "jar"_L1,
        "jnlp"_L1, "jnlps"_L1, "ldap"_L1, "ldaps"_L1,
        // Linux file managers and settings (GIO and KIO).
        "admin"_L1, "applications"_L1, "computer"_L1, "desktop"_L1, "recent"_L1, "trash"_L1, "help"_L1, "ghelp"_L1,
        "info"_L1, "man"_L1, "settings"_L1, "systemsettings"_L1,
        // Remote shells and shares: a terminal, or a mount that sends the user's logon.
        "smb"_L1, "nfs"_L1, "afp"_L1, "ftp"_L1, "ftps"_L1, "sftp"_L1, "fish"_L1, "dav"_L1, "davs"_L1, "ssh"_L1,
        "telnet"_L1, "rlogin"_L1, "tn3270"_L1, "rdp"_L1, "vnc"_L1,
    };
    // One letter is a Windows drive ("C:\..."). New ms-* handlers appear with every Windows version.
    return scheme.size() < 2 || scheme.startsWith("ms-"_L1) || isOneOf(scheme, forbidden);
}

/** True when `text` is plain URL characters: nothing a shell, a desktop file or a dialog could read differently. */
bool isPlainUrlText(const QString& text)
{
    return std::ranges::all_of(text, [](QChar c)
    {
        const char16_t u = c.unicode();
        return (u >= u'a' && u <= u'z') || (u >= u'A' && u <= u'Z') || (u >= u'0' && u <= u'9')
            || QStringView(u"-_.!~*();/?:@&=+$,#[]%").contains(c);
    });
}

void trimNameEnd(QString& name)
{
    while (!name.isEmpty() && (name.back() == u'.' || name.back().isSpace() || name.back().isHighSurrogate())) { name.chop(1); }
}

} // namespace

bool isWeb(const QUrl& url)
{
    // "https://evil.example\@good.example": a browser goes to evil.example, QUrl reads good.example with a user name.
    const bool ambiguous = url.userInfo(QUrl::FullyEncoded).contains("%5C"_L1, Qt::CaseInsensitive);
    return url.isValid() && isWebScheme(url.scheme()) && !url.host().isEmpty() && !ambiguous;
}

NormalizedAddress normalizeServiceAddress(const QString& typed)
{
    const auto refuse = [](const QString& error) { return NormalizedAddress { QUrl(), false, error }; };
    const QString notAnAddress = u"That doesn't look like a web address."_s;
    const QString tooLong = u"That web address is too long."_s;

    const QString text = typed.trimmed();
    if (text.isEmpty()) { return refuse(u"Enter the app's web address."_s); }
    if (text.size() > ServiceAddressLimit) { return refuse(tooLong); }

    // "localhost:3000" is a host and port, not a scheme.
    static const QRegularExpression startsWithScheme(u"^[a-z][a-z0-9+.-]*:(?![0-9])"_s, QRegularExpression::CaseInsensitiveOption);
    const QUrl parsed(startsWithScheme.match(text).hasMatch() ? text : "https://"_L1 + text, QUrl::TolerantMode);
    if (!parsed.scheme().isEmpty() && !isWebScheme(parsed.scheme()))
    {
        return refuse(u"App addresses must start with https:// (or http://)."_s);
    }
    // Browsers read a backslash as a slash and drop control characters; QUrl does neither, so it would check a
    // different host than the one that loads.
    const bool ambiguous = std::ranges::any_of(text, [](QChar c) { return c == u'\\' || c.category() == QChar::Other_Control; });
    if (ambiguous || !isWeb(parsed) || parsed.host(QUrl::FullyEncoded).contains(u'%')) { return refuse(notAnAddress); }
    if (parsed.authority(QUrl::FullyEncoded).contains(u'@'))
    {
        return refuse(u"Leave the user name and password out of the address. You sign in inside the app."_s);
    }

    QUrl url = parsed;
    canonicaliseWeb(url);
    // Encoding can make it longer, and what is saved must be accepted again when it is loaded.
    if (url.toString(QUrl::FullyEncoded).size() > ServiceAddressLimit) { return refuse(tooLong); }
    return { url, url.scheme() == "http"_L1, QString() };
}

QString originOf(const QUrl& url)
{
    if (!isWeb(url)) { return QString(); }
    const QString host = url.host(QUrl::FullyEncoded);
    QString origin = url.scheme() + "://"_L1 + (host.contains(u':') ? u'[' + host + u']' : host);
    const int port = url.port(-1);
    if (port != -1 && port != defaultPort(url.scheme())) { origin += u':' + QString::number(port); }
    return origin;
}

QString siteOf(const QString& host)
{
    QString name = host.toLower();
    if (name.contains(u':')) { return name; } // IPv6, with or without brackets.
    if (name.endsWith(u'.')) { name.chop(1); }

    QUrl url;
    url.setHost(name);
    const QString canonical = url.host(QUrl::FullyEncoded);
    if (canonical.isEmpty() || canonical.size() > HostLimit) { return name; }
    name = canonical;

    const QStringView lastLabel = QStringView(name).sliced(name.lastIndexOf(u'.') + 1);
    const bool numeric = std::ranges::all_of(lastLabel, [](QChar c) { return c >= u'0' && c <= u'9'; });
    if (numeric || lastLabel.size() == name.size()) { return name; } // IPv4, or a single label such as "localhost".

    const SuffixList suffixes;
    static const bool usable = suffixes.isUsable();
    if (!usable) { return name; }

    // From the whole name towards the last label: the first suffix found is the longest, and the site is that suffix
    // with one more label. A name that is itself a suffix is its own site.
    qsizetype site = 0;
    qsizetype start = 0;
    for (;;)
    {
        const QString candidate = name.sliced(start);
        if (suffixes.contains(candidate)) { return name.sliced(site); }
        const qsizetype dot = name.indexOf(u'.', start);
        if (dot < 0) { return name.sliced(site); } // An unknown top-level domain is a suffix by itself.
        // Every name under the parent is a suffix ("*.kawasaki.jp") except this one, so it is a site.
        if (suffixes.contains("comms-hub-wildcard"_L1 + name.sliced(dot))) { return candidate; }
        site = start;
        start = dot + 1;
    }
}

bool sameSite(const QUrl& a, const QUrl& b)
{
    return isWeb(a) && isWeb(b) && a.scheme() == b.scheme() && siteOf(a.host(QUrl::FullyEncoded)) == siteOf(b.host(QUrl::FullyEncoded));
}

QList<QUrl> siteAliases(const Service& service)
{
    // A built-in app's default address is among them, so it keeps its own site when the user has changed the address.
    QList<QUrl> aliases;
    if (const catalog::App* const app = catalog::rowOf(service))
    {
        for (const QLatin1StringView origin : app->sisters) { aliases.append(QUrl(origin + u'/', QUrl::StrictMode)); }
    }
    return aliases;
}

bool isLanding(const QUrl& address, const Service& service, const QUrl& openStep)
{
    if (!isWeb(address) || isSignInPage(address, service)) { return false; }
    if (service.url.scheme() == "https"_L1 && address.scheme() != "https"_L1) { return false; }
    // From an address that is not encrypted anybody on the network can lead on to a site of his own. The step from http to https
    // on one site is the good one: there the site has to prove its name.
    const QUrl& open = service.url.scheme() == "http"_L1 ? service.url : openStep;
    if (!open.isEmpty() && siteOf(address.host(QUrl::FullyEncoded)) != siteOf(open.host(QUrl::FullyEncoded))) { return false; }
    // Where a ready-made app lives is known. A company's sign-in page must not become its own site and get what that gets.
    const catalog::App* const app = service.builtIn ? nullptr : catalog::forAddress(service.url);
    return !app || catalog::isHome(address, *app);
}

bool isOwned(const QUrl& url, const Service& service, const QUrl& landing)
{
    const catalog::App* const app = service.builtIn ? nullptr : catalog::forAddress(service.url);
    // What is owned may show alerts, and keeps the camera after one yes. Beside the mail there are other things on these sites:
    // strangers' files and forms.
    if (app && app->onlyNamed) { return catalog::isHome(url, *app); }
    if (sameSite(url, service.url)) { return true; }
    // On "cloud.microsoft" there is more than one product, so beside its own site it has only the very places its row names.
    const bool exact = app != nullptr;
    const auto isThere = [&, origin = originOf(url)](const QUrl& place)
    {
        return exact ? !origin.isEmpty() && origin == originOf(place) : sameSite(url, place);
    };
    return isThere(landing) || std::ranges::any_of(siteAliases(service), isThere);
}

bool isIdentityProvider(const QUrl& url)
{
    static constexpr QLatin1StringView origins[] { "https://accounts.google.com"_L1, "https://login.microsoftonline.com"_L1,
                                                   "https://login.live.com"_L1 };
    return isOneOf(originOf(url), origins);
}

bool isSignInPage(const QUrl& url, const Service& service)
{
    if (!isWeb(url) || url.scheme() != "https"_L1) { return false; }
    // An app that is itself on a provider's address (a custom app for the account page) is at home there.
    if (isIdentityProvider(url)) { return originOf(url) != originOf(service.url); }
    const catalog::App* const app = catalog::rowOf(service);
    return app && catalog::isAt(url, app->signIn);
}

WindowDecision decideNewWindow(const QUrl& target, const QUrl& opener, const Service& service)
{
    // window.open() with no address: the opener fills the window in itself (Gmail's pop-out compose).
    if (target.isEmpty() || target == QUrl(u"about:blank"_s)) { return WindowDecision::Popup; }
    const QString origin = originOf(target);
    const catalog::App* const app = catalog::rowOf(service);
    const bool isListed = app && std::ranges::any_of(app->windows, [&](QLatin1StringView window) { return origin == window; });
    if (!origin.isEmpty() && (origin == originOf(service.url) || origin == originOf(opener) || isIdentityProvider(target) || isListed))
    {
        return WindowDecision::Popup;
    }
    return classifyExternal(target).action == ExternalAction::Block ? WindowDecision::Block : WindowDecision::External;
}

ExternalVerdict classifyExternal(const QUrl& url)
{
    if (!url.isValid() || url.isRelative()) { return {}; }

    const QString scheme = url.scheme();
    const QString appName = knownAppFor(scheme);
    if (appName.isEmpty() && isForbiddenScheme(scheme)) { return {}; }
    if (scheme.startsWith("ms-"_L1) && !opensWebDocument(url)) { return {}; }

    QUrl clean = url;
    if (isWebScheme(scheme))
    {
        if (!isWeb(url)) { return {}; }
        // "https://accounts.google.com@evil.example": only there to mislead, and a password would show up in the
        // process list.
        clean.setUserInfo(QString());
        canonicaliseWeb(clean);
    }
    else if (scheme == "mailto"_L1 || scheme == "tel"_L1)
    {
        clean.setFragment(QString());                       // Neither has one, so it could only hide something from the next line.
        if (scheme == "mailto"_L1) { keepSafeMailFields(clean); }
    }

    // QUrl leaves the single quote alone. A scheme always starts with a letter, so the result never looks like an option.
    const QString text = clean.toString(QUrl::FullyEncoded).replace(u'\'', "%27"_L1);
    if (text.size() > ExternalUrlLimit || !isPlainUrlText(text)) { return {}; }
    clean = QUrl(text, QUrl::StrictMode);
    if (!clean.isValid() || clean.scheme() != scheme) { return {}; }

    const bool direct = isWebScheme(scheme) || scheme == "mailto"_L1 || scheme == "tel"_L1;
    return { direct ? ExternalAction::Open : ExternalAction::Confirm, clean, appName };
}

QString safeFileName(const QString& suggested)
{
    const qsizetype separator = std::max(suggested.lastIndexOf(u'/'), suggested.lastIndexOf(u'\\'));
    QString name;
    for (const QChar c : QStringView(suggested).sliced(separator + 1))
    {
        const QChar::Category category = c.category();
        if (isBidiControl(c.unicode())) { continue; }
        const bool replaced = category == QChar::Other_Control || category == QChar::Separator_Line
            || category == QChar::Separator_Paragraph || QStringView(u"<>:\"|?*").contains(c);
        name += replaced ? QChar(u'_') : c;
    }
    trimNameEnd(name);
    name = name.trimmed();
    if (name.isEmpty()) { name = u"download"_s; }

    // A leading dot hides the file, and that is how start-up files are named.
    if (name.startsWith(u'.'))
    {
        while (name.startsWith(u'.')) { name.remove(0, 1); }
        name.prepend(u'_');
    }

    // Windows gives these names to devices, with any extension and even with spaces before it.
    static const QRegularExpression reserved(
        u"^(?:con|prn|aux|nul|conin\\$|conout\\$|clock\\$|com[0-9\u00B9\u00B2\u00B3]|lpt[0-9\u00B9\u00B2\u00B3])\\s*(?:\\.|$)"_s,
        QRegularExpression::CaseInsensitiveOption);
    if (reserved.match(name).hasMatch()) { name.prepend(u'_'); }

    if (name.size() > FileNameLimit || name.toUtf8().size() > FileNameByteLimit)
    {
        // The end of the name says what kind of file it is, so the middle goes. A longer "extension" is just a sentence.
        const qsizetype dot = name.lastIndexOf(u'.');
        const QString extension = dot > 0 && name.size() - dot <= 20 ? name.sliced(dot) : QString();
        name = name.left(std::min(FileNameLimit, name.size()) - extension.size());
        while (name.toUtf8().size() + extension.toUtf8().size() > FileNameByteLimit) { name.chop(1); }
        if (name.back().isHighSurrogate()) { name.chop(1); }
        name += extension;
        trimNameEnd(name);
    }
    return name;
}

} // namespace hub::url
