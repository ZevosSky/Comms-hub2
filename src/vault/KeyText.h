/**
 * @file KeyText.h
 * @brief A key as 64 letters. Not every keyring gives back bytes as it got them.
 */
#pragma once

#include "vault/PrivateFile.h"
#include "vault/SecretKey.h"

#include <QByteArrayView>

#include <optional>

namespace hub
{

inline SecretBytes textOf(const SecretKey& key)
{
    constexpr char Letters[] = "0123456789abcdef";
    SecretBytes text;
    text.reserve(2 * SecretKey::Bytes);
    for (std::size_t i = 0; i < SecretKey::Bytes; ++i)
    {
        text.push_back(Letters[key.data()[i] >> 4]);
        text.push_back(Letters[key.data()[i] & 15]);
    }
    return text;
}

/** Not set: anything but the 64 letters. */
inline std::optional<SecretKey> keyFrom(QByteArrayView text)
{
    if (text.size() != qsizetype(2 * SecretKey::Bytes)) { return std::nullopt; }
    SecretKey key;
    for (qsizetype i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        const int value = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (value < 0) { return std::nullopt; }
        std::uint8_t& byte = key.data()[i / 2];
        byte = std::uint8_t(byte * 16 + value);
    }
    return key;
}

} // namespace hub
