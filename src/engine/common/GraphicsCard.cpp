/**
 * @file GraphicsCard.cpp
 * @brief Looks for --no-gpu.
 */
#include "engine/common/GraphicsCard.h"

#include <cstring>

namespace hub
{

bool refusesGraphicsCard(int argc, const char* const* argv)
{
    for (int i = 1; i < argc; ++i)
    {
        // The value of --profile-dir is not an option, whatever it looks like.
        if (std::strcmp(argv[i], "--profile-dir") == 0) { ++i; }
        else if (std::strcmp(argv[i], "--no-gpu") == 0) { return true; }
    }
    return false;
}

} // namespace hub
