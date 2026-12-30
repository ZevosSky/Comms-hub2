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

#include <QApplication>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int StepAsideMs = 1000;           ///< Time to read the line in the bubble.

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
    if (whereIs(*program)) { showStatus(u"Added %1."_s.arg(program->name), Tone::Info, {}, id); }
    else { tellNotInstalled(*program, words::addedNotInstalled(program->name)); }
}

void HubApp::openProgram(const QString& id)
{
    const programs::Program* const program = programs::byId(id);
    if (m_closing || !program || !isIn(m_config->config(), *program)) { return; }
    const std::optional<FoundProgram> found = whereIs(*program);
    if (!found) { tellNotInstalled(*program, words::notInstalled(program->name)); return; }
    showStatus(u"Opening %1…"_s.arg(program->name), Tone::Info, {}, id);
    stepAside();
    // Until its window is there it can take some seconds. Started once more in them, it could come twice.
    if (!m_programStarts.take(id, monotonicMs())) { return; }
    askLeave(this, hostWindow(), [this, program, found, id](const QString& leave)
    {
        if (m_closing) { return; }
        if (!(m_options.startProgram ? m_options.startProgram(*found, leave) : startProgram(*found, leave)))
        {
            m_programStarts.forget(id);
            m_stepAside.stop();                             // The dock has to say why nothing came.
            showStatus(words::notStarted(program->name), Tone::Error, {}, id);
        }
    });
}

/**
 * The dock would lie above the other program's window. It folds a little later: the second half of a double click must not go to what is
 * behind it.
 */
void HubApp::stepAside()
{
    if (dockMode() && m_dock) { m_stepAside.start(std::max(StepAsideMs, QApplication::doubleClickInterval())); }
}

void HubApp::removeProgram(const QString& id)
{
    const programs::Program* const program = programs::byId(id);
    if (!program || !isIn(m_config->config(), *program)) { return; }
    m_config->update([&](HubConfig& config) { config.programs.removeIf([&](const ProgramEntry& entry) { return entry.key == program->key; }); });
    showStatus(u"Removed %1."_s.arg(program->name), Tone::Info, {}, id);
}

std::optional<FoundProgram> HubApp::whereIs(const programs::Program& program) const
{
    return m_options.findProgram ? m_options.findProgram(program) : findProgram(program);
}

void HubApp::tellNotInstalled(const programs::Program& program, const QString& text)
{
    const QString id = programs::idOf(program.key);
    showStatus(text, Tone::Error, { u"Get %1"_s.arg(program.name), [this, &program, id]()
    {
        openLink(program.page, id, program.name);           // The table's row lives as long as the program.
    } }, id);
}

} // namespace hub
