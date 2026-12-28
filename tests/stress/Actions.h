/**
 * @file Actions.h
 * @brief What the hands do. draw() thinks of a next step for what is on the screen now; beats() turns a step into single
 *        movements, the same way when it is new and when it is replayed.
 */
#pragma once

#include "Controls.h"
#include "Dice.h"
#include "Step.h"
#include "input/Input.h"

#include <QHash>
#include <QList>

#include <initializer_list>
#include <optional>

namespace stress
{

class World;

class Actions
{
public:
    Actions(Dice& dice, const World& world) : m_dice(dice), m_world(world) {}

    Step draw(int number);

    /** Of a step whose targets have been looked up. Empty when it has nothing to do with the hands. */
    static QList<Beat> beats(const Step& step);
    /** Gives each target its place on the screen of now. False: the control of the first one is not there. */
    static bool aim(Step& step);

private:
    Target onControl(const Control& control);
    Target somewhere();
    Target anyTarget();
    std::optional<Control> pick(const QList<Control>& from, std::initializer_list<ControlKind> kinds);
    QString oddText();
    void drawDrag(Step& step, const QList<Control>& controls);
    void drawKeys(Step& step);

    Dice& m_dice;
    const World& m_world;
    QHash<QString, int> m_turns;                            ///< How often a control has been chosen.
};

} // namespace stress
