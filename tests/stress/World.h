/**
 * @file World.h
 * @brief What happens by itself while somebody clicks: apps, pages, the desktop and the network.
 */
#pragma once

#include "Dice.h"
#include "Step.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <functional>
#include <utility>

namespace hub
{
class HubApp;
}

namespace stress
{

class Pages;

/** What the world may change. */
struct Reach
{
    std::function<hub::HubApp*()> hub;                      ///< Null between two lives.
    Pages* pages = nullptr;
    double* textScale = nullptr;                            ///< Of the system's font.
    QString dataFolder;
    bool ownScreen = false;                                 ///< Nobody else uses this screen, so its size may change.
};

class World
{
public:
    explicit World(Reach reach) : m_reach(std::move(reach)) {}

    /** Fills in event, app and value. */
    void draw(Dice& dice, Step& step) const;
    void happen(const QString& event, const QString& app, int value);
    /** Whether the program was told to end from its tray menu since the last call. */
    bool takeQuitAsked() { return std::exchange(m_quitAsked, false); }
    /** Everything that lasts is as it was at the start: network, text size, screen, memory. */
    void calm();

private:
    Reach m_reach;
    QByteArray m_ballast;                                   ///< Memory that comes and goes, for the figures in the panel.
    bool m_quitAsked = false;
};

/** The program started a second time: asks the first one to show itself, and ends. For main(). */
int runSecondStart(int argc, char** argv, const QString& dataFolder);

} // namespace stress
