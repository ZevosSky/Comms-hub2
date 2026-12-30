/**
 * @file HubAppPrograms.cpp
 * @brief The buttons in the rail that belong to other programs, see core/Programs.h.
 *
 * Only a press of the user gets here: on the tile, in its menu, in the panel, behind "+", or on Ctrl and its number. No page and no
 * message has a way to it.
 */
#include "app/HubApp.h"

#include "app/MonotonicClock.h"
#include "core/ConfigStore.h"
#include "core/Programs.h"
#include "ui/Words.h"

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

bool isIn(const HubConfig& config, const programs::Program& program)
{
    return std::ranges::any_of(config.programs, [&](const ProgramEntry& entry) { return entry.key == program.key; });
}

} // namespace

void HubApp::addProgram(const QString& id)
{
    const programs::Program* const program = programs::byId(id);
    if (!program) { return; }
    if (isIn(m_config->config(), *program)) { openProgram(id); return; }
    m_config->update([&](HubConfig& config) { config.programs.append({ program->key, int(config.services.size()) }); });
    if (whereIs(*program)) { showStatus(u"Added %1."_s.arg(program->name)); }
    else { tellNotInstalled(*program); }
}

void HubApp::openProgram(const QString& id)
{
    const programs::Program* const program = programs::byId(id);
    if (m_closing || !program || !isIn(m_config->config(), *program)) { return; }
    if (!m_programStarts.take(id, monotonicMs())) { return; } // A double click would start it twice.
    const std::optional<FoundProgram> found = whereIs(*program);
    if (!found) { tellNotInstalled(*program); return; }
    showStatus(u"Opening %1…"_s.arg(program->name));
    askLeave(this, hostWindow(), [this, program, found](const QString& leave)
    {
        if (m_closing) { return; }
        if (!(m_options.startProgram ? m_options.startProgram(*found, leave) : startProgram(*found, leave)))
        {
            showStatus(words::notStarted(program->name), Tone::Error);
            return;
        }
        if (dockMode() && m_dock) { m_dock->collapse(); }   // It would lie above the other program's window.
    });
}

void HubApp::removeProgram(const QString& id)
{
    const programs::Program* const program = programs::byId(id);
    if (!program || !isIn(m_config->config(), *program)) { return; }
    m_config->update([&](HubConfig& config) { config.programs.removeIf([&](const ProgramEntry& entry) { return entry.key == program->key; }); });
    showStatus(u"Removed %1."_s.arg(program->name));
}

std::optional<FoundProgram> HubApp::whereIs(const programs::Program& program) const
{
    return m_options.findProgram ? m_options.findProgram(program) : findProgram(program);
}

void HubApp::tellNotInstalled(const programs::Program& program)
{
    showStatus(words::notInstalled(program.name), Tone::Error, { u"Get %1"_s.arg(program.name), [this, &program]()
    {
        openLink(program.page, programs::idOf(program.key), program.name); // The table's row lives as long as the program.
    } });
}

} // namespace hub
