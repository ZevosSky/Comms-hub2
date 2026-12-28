/**
 * @file SecretText.h
 * @brief Text that is overwritten before its memory is given back, for what would let somebody into an account.
 */
#pragma once

#include <cstddef>
#include <new>
#include <string>

namespace hub
{

/** Overwrites memory. Through volatile, or a compiler would leave it out: nobody reads that memory any more. */
inline void wipe(void* memory, std::size_t bytes) noexcept
{
    volatile unsigned char* at = static_cast<volatile unsigned char*>(memory);
    for (; bytes > 0; --bytes) { *at++ = 0; }
}

template <class T>
struct WipingAllocator
{
    using value_type = T;

    WipingAllocator() noexcept = default;
    template <class Other>
    WipingAllocator(const WipingAllocator<Other>&) noexcept {}

    T* allocate(std::size_t count) { return static_cast<T*>(::operator new(count * sizeof(T))); }
    void deallocate(T* memory, std::size_t count) noexcept
    {
        wipe(memory, count * sizeof(T));
        ::operator delete(memory);
    }
    template <class Other>
    bool operator==(const WipingAllocator<Other>&) const noexcept { return true; }
};

/** Also when it grows. Only a text of a few characters lies in the object itself, and no key is that short. */
using SecretText = std::basic_string<char16_t, std::char_traits<char16_t>, WipingAllocator<char16_t>>;

} // namespace hub
