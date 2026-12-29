/**
 * @file UrlPolicy.h
 * @brief Every rule about addresses: what may be a service, what counts as an app's own site, what may leave the app.
 *
 * Port of electron/urlPolicy.js, linkPolicy.js and popupPolicy.js.
 */
#pragma once

#include "core/Types.h"

#include <QString>
#include <QStringList>
#include <QUrl>

namespace hub::url
{

struct NormalizedAddress
{
    QUrl url;          ///< Empty when refused.
    bool insecure = false;
    QString error;     ///< Ready to show in the dialog.
};

/** Validates an address someone typed. Bare hosts get https://. Only http(s) with a host and no user:password. */
NormalizedAddress normalizeServiceAddress(const QString& typed);

bool isWeb(const QUrl& url);              ///< http or https, valid, with a host.
QString originOf(const QUrl& url);        ///< "https://host[:port]", or empty when not http(s).

/** Registrable domain by the Public Suffix List, private suffixes included. IPs and single labels are themselves. */
QString siteOf(const QString& host);
bool sameSite(const QUrl& a, const QUrl& b); ///< Scheme and site match. Opaque origins never match.

/** Fixed sister sites of a ready-made app (Teams: teams.live.com, teams.cloud.microsoft; Messenger: messenger.com). */
QList<QUrl> siteAliases(const Service& service);

/**
 * Whether `address`, where the home address has led, is the app's own. Not a sign-in page, and never less safe than home.
 * `openStep`: the first address on the way there that is not encrypted, if there was one.
 */
bool isLanding(const QUrl& address, const Service& service, const QUrl& openStep);

/** The app's own site: its address, its aliases, and where its home address landed. Never the page it shows now. */
bool isOwned(const QUrl& url, const Service& service, const QUrl& landing);

enum class WindowDecision { Popup, External, Block };
/** Same origin as the service or its opener, blank, a sign-in provider, or a window that belongs to a ready-made app: Popup.
 *  Other web links: External. */
WindowDecision decideNewWindow(const QUrl& target, const QUrl& opener, const Service& service);
/**
 * The page an app shows when nobody is signed in: a sign-in provider, or the app's own log-in or welcome page. Such an app
 * has nothing to deliver, so it is not kept running in the background. When in doubt the answer is false: a signed-in
 * app taken for signed out would miss messages.
 */
bool isSignInPage(const QUrl& url, const Service& service);
bool isIdentityProvider(const QUrl& url); ///< https only: accounts.google.com, login.microsoftonline.com, login.live.com

enum class ExternalAction { Open, Confirm, Block };
struct ExternalVerdict
{
    ExternalAction action = ExternalAction::Block;
    QUrl url;
    QString appName;   ///< "Microsoft Teams" for msteams:, empty when unknown.
};
/** http, https, mailto and tel open; known app links ask; local, script and ms-* schemes are blocked. */
ExternalVerdict classifyExternal(const QUrl& url);

/** Reduces a page-supplied download name to a safe file name: no path, no control or bidi characters, no reserved
 *  Windows names, no leading dot, no trailing dots or spaces, at most 200 characters, never empty. */
QString safeFileName(const QString& suggested);

} // namespace hub::url
