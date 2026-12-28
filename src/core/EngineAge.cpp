/**
 * @file EngineAge.cpp
 * @brief See EngineAge.h.
 */
#include "core/EngineAge.h"

#include <QVersionNumber>

namespace hub
{

bool lacksSecurityFixes(QStringView fixes, QStringView known, QDate since, QDate today)
{
    const auto has = QVersionNumber::fromString(fixes);
    const auto wanted = QVersionNumber::fromString(known);
    if (has.isNull() || wanted.isNull() || has > wanted) { return false; }
    return has < wanted || (since.isValid() && since.daysTo(today) > EngineGoodForDays);
}

} // namespace hub
