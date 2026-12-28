/**
 * @file SignInWatch.h
 * @brief Whether a page has just left a sign-in page, and so may have a fresh sign-in to keep.
 */
#pragma once

#include "core/Types.h"
#include "core/UrlPolicy.h"

#include <utility>

namespace hub
{

class SignInWatch
{
public:
    explicit SignInWatch(Service service) : m_service(std::move(service)) {}

    /** The page is here now. Without an address: it has gone, such as a window that was opened only to sign in. */
    bool hasLeft(const QUrl& address = {}) { return std::exchange(m_isAtSignIn, url::isSignInPage(address, m_service)) && !m_isAtSignIn; }

private:
    const Service m_service;
    bool m_isAtSignIn = false;
};

} // namespace hub
