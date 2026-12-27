/**
 * @file Themes.h
 * @brief One creating function per theme. ThemeHost.cpp has the table that names them.
 *
 * A new theme is one file here with a class derived from Theme, one function below and one line in the table.
 */
#pragma once

#include "ui/Theme.h"

namespace hub
{

std::unique_ptr<Theme> createSoftTheme(const Theme::Setting& setting);

} // namespace hub
