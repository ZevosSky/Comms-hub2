/**
 * @file Themes.h
 * @brief One creating function per theme. ThemeHost.cpp has the table that names them.
 *
 * A new theme is one file here with a class derived from Theme, one function below and one line in the table. It says what
 * is its own: colours, measures, the numbers the shared views take, a shape painted differently, or a view of its own.
 */
#pragma once

#include "ui/Theme.h"

namespace hub
{

std::unique_ptr<Theme> createTypeTheme(const Theme::Setting& setting);
std::unique_ptr<Theme> createSoftTheme(const Theme::Setting& setting);

} // namespace hub
