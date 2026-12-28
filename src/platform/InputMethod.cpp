/**
 * @file InputMethod.cpp
 * @brief See InputMethod.h.
 */
#include "platform/InputMethod.h"

#include <QCoreApplication>
#include <QDir>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr auto Modules = "QT_IM_MODULES";
constexpr auto Module = "QT_IM_MODULE";                     ///< Older, and holds one name only.
constexpr auto Portal = "IBUS_USE_PORTAL";                  ///< Else Qt looks for the program ibus-daemon and gives up without it.

} // namespace

QByteArray inputMethodsFor(const QByteArray& wanted, const QStringList& folders)
{
    const QList<QByteArray> names = wanted.split(';');
    const auto isFcitx = [](const QByteArray& name) { return name == "fcitx" || name == "fcitx5"; };
    if (std::ranges::none_of(names, isFcitx)) { return {}; }
    const auto hasFcitx = [](const QString& folder)
    {
        return !QDir(folder + u"/platforminputcontexts"_s).entryList({ u"*fcitx*"_s }, QDir::Files).isEmpty();
    };
    if (std::ranges::any_of(folders, hasFcitx)) { return {}; }
    return names.contains("ibus") ? wanted : wanted + ";ibus";
}

InputMethodForStart::InputMethodForStart()
{
    if (qEnvironmentVariableIsSet(Portal)) { return; }      // Somebody knows better.
    m_modules = qgetenv(Modules);
    const QByteArray modules = inputMethodsFor(m_modules.isEmpty() ? qgetenv(Module) : m_modules, QCoreApplication::libraryPaths());
    if (modules.isEmpty()) { return; }
    m_changed = true;
    qputenv(Modules, modules);
    qputenv(Portal, "1");
}

InputMethodForStart::~InputMethodForStart()
{
    if (!m_changed) { return; }
    qunsetenv(Portal);
    if (m_modules.isEmpty()) { qunsetenv(Modules); }
    else { qputenv(Modules, m_modules); }
}

} // namespace hub
