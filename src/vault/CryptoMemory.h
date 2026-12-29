/**
 * @file CryptoMemory.h
 * @brief A build with AddressSanitizer looks here at the memory that libcrypto is about to use. Any other build does nothing.
 *
 * libcrypto itself is built without the sanitizer. If it is given memory that is too short, or that has gone, it uses that without
 * a word, and what falls over it later is something else.
 */
#pragma once

#include <cstddef>

#if defined(__SANITIZE_ADDRESS__)                           // GCC. Clang is asked in its own way.
#define HUB_HAS_ADDRESS_SANITIZER
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HUB_HAS_ADDRESS_SANITIZER
#endif
#endif

#ifdef HUB_HAS_ADDRESS_SANITIZER
#include <sanitizer/asan_interface.h>
#endif

namespace hub::crypto
{

/** All of it, or the sanitizer reports the first byte that is not and ends the program. */
inline void mustBeOurs([[maybe_unused]] const void* memory, [[maybe_unused]] std::size_t bytes) noexcept
{
#ifdef HUB_HAS_ADDRESS_SANITIZER
    const void* const bad = __asan_region_is_poisoned(const_cast<void*>(memory), bytes);
    if (bad) { [[maybe_unused]] const char touched = *static_cast<const volatile char*>(bad); }
#endif
}

} // namespace hub::crypto
