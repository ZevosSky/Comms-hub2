/**
 * @file SessionCookies.h
 * @brief The session cookies of an app, kept in memory while it sleeps.
 *
 * Edge drops them with the last page of a profile, and some sites keep the key to a sign-in in one (Outlook, Teams).
 *
 * WHY DEVTOOLS. WebView2's CookieManager can't tell that a cookie is partitioned, nor that its SameSite was never given,
 * which is not the same as any value it has. DevTools (Network.getAllCookies, Network.setCookies) tells both, and also the
 * scheme and the port a cookie came from. So its text goes back as it came. Only the domain takes a thought: a cookie of
 * one host is set by an address, a cookie of a whole domain by its name with the dot in front.
 *
 * EXACTLY, OR NOT AT ALL. What was put back is read again, and a cookie that is not the same in every letter is deleted.
 *
 * OUR OWN ONE. Edge also drops them while other pages of the profile stay open. Nothing says so, and a cookie that is missing may
 * as well have been deleted by its site, which is what a sign-out does. So there is one of ours among them, at an address that
 * nobody has: if that has gone, too, it was Edge. It is never counted.
 */
#pragma once

#include "engine/common/SecretText.h"

#include <QString>

#include <functional>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

namespace hub
{

class SessionCookies
{
public:
    static constexpr std::size_t MaxCount = 400;             ///< Per profile. A browser keeps 180 for a site.
    static constexpr std::size_t MaxCharacters = 512 * 1024; ///< All of them together.

    /** From an answer to Network.getAllCookies. Leaves out what could not come back unchanged. Not set: it is no such answer. */
    static std::optional<SessionCookies> from(std::u16string_view answer);

    static SessionCookies ours();                            ///< It alone.
    static SecretText toFindOurs();                          ///< For Network.getCookies, which then shows no other one.
    bool hasOurs() const noexcept { return m_hasOurs; }

    bool isEmpty() const noexcept { return m_cookies.empty(); }
    std::size_t count() const noexcept { return m_cookies.size(); }

    SecretText answer() const;                               ///< As from() reads it.
    /** For Network.setCookies. The oldest first, as pages get them, and ours last. */
    SecretText toSet() const;
    SecretText toSet(std::size_t index) const;
    /** For Network.deleteCookies: what is there `now` in the place of one of these and is not the same. */
    std::vector<SecretText> toDelete(const SessionCookies& now) const;
    /** Those of these that are not there `now`, not even with another value. */
    SessionCookies missingIn(const SessionCookies& now) const;
    void add(const SessionCookies& others);

private:
    std::vector<SecretText> m_cookies;                       ///< Each as Edge wrote it.
    bool m_hasOurs = false;
};

/**
 * Those of the apps that sleep. Never written to disk, and scrambled, so that a memory dump or the page file does not have what
 * is kept in here. That goes for our copies: the text in which Edge hands the cookies over is Edge's, and nobody overwrites it.
 */
class SessionVault
{
public:
    static constexpr std::size_t BlockBytes = 16;

    /** Works in place, on a multiple of BlockBytes. False: it could not. */
    struct Cipher
    {
        std::function<bool(void* memory, std::size_t bytes)> lock;
        std::function<bool(void* memory, std::size_t bytes)> unlock;
    };

    explicit SessionVault(Cipher cipher) : m_cipher(std::move(cipher)) {}

    void put(const QString& profile, const SessionCookies& cookies); ///< Instead of what was there.
    std::optional<SessionCookies> get(const QString& profile) const; ///< It stays in here until drop().
    void drop(const QString& profile) { m_locked.erase(profile); }
    bool isEmpty() const noexcept { return m_locked.empty(); }

private:
    const Cipher m_cipher;
    std::map<QString, SecretText> m_locked;
};

} // namespace hub
