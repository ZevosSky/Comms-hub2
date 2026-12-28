/**
 * @file NoSystemInput.cpp
 * @brief For a build without XTEST: only the way through Qt is left.
 */
#include "input/Input.h"

namespace stress
{

std::unique_ptr<Input> Input::ofSystem(QString* problem)
{
    *problem = QStringLiteral("This build has no way to the system's mouse and keyboard: the XTEST library for xcb was missing.");
    return nullptr;
}

} // namespace stress
