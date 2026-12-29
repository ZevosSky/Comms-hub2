/**
 * @file UpdateInstall.cpp
 * @brief What the ways have in common.
 */
#include "app/UpdateInstall.h"

#include <QCryptographicHash>

namespace hub
{

QByteArray hashOf(QIODevice& file, const std::atomic_bool& stop)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray part(1024 * 1024, Qt::Uninitialized);
    while (!stop)
    {
        const qint64 got = file.read(part.data(), part.size());
        if (got == 0) { return hash.result(); }
        if (got < 0) { break; }
        hash.addData(QByteArrayView(part.constData(), got));
    }
    return {};
}

} // namespace hub
