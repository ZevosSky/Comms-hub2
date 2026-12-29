/**
 * @file Version.cpp
 * @brief COMMSHUB_VERSION comes from CMakeLists.txt, for this file alone.
 */
#include "core/Version.h"

namespace hub
{

const char* version()
{
    return COMMSHUB_VERSION;
}

} // namespace hub
