/**
 * @file Tour.cpp
 * @brief See Tour.h.
 */
#include "Tour.h"

#include "Controls.h"

#include <QCursor>

using namespace Qt::StringLiterals;

namespace stress
{

namespace
{

Step event(const QString& name, const QString& of = {})
{
    Step step { .action = u"event"_s };
    step.event = name;
    step.app = of;
    return step;
}

const Step Rest { .action = u"rest"_s };
const Step Home { .action = u"home"_s };

} // namespace

/** The window has just come, or the dock. */
void Tour::visit(const QStringList& names)
{
    for (const QString& name : names)
    {
        const bool inDock = m_part == Part::Dock;
        if (inDock)
        {
            add(event(u"tray dock"_s));
            add(Rest);
        }
        else { add(event(u"scroll to"_s, name)); }
        Step spam { .action = u"spam"_s, .count = m_count, .every = m_every, .hold = m_every / 3 };
        spam.first.control = name;
        add(spam);
        add(Rest);
        add(Home);
    }
}

std::optional<Step> Tour::next(int number)
{
    while (m_waiting.isEmpty())
    {
        if (m_part == Part::Over) { return std::nullopt; }
        if (m_part == Part::Start)
        {
            m_part = Part::Window;
            add(Home);
            break;
        }
        if (m_part == Part::Window)
        {
            visit(namesToPress({ u"main"_s }));
            m_part = Part::Dock;
            add(event(u"tray dock"_s));
            add(Rest);
            break;
        }
        visit(namesToPress({ u"strip"_s, u"bubble"_s }));
        m_part = Part::Over;
    }
    if (m_waiting.isEmpty()) { return std::nullopt; }
    Step step = m_waiting.takeFirst();
    step.number = number;
    // Qt only notices with the next movement that something else lies under the pointer now.
    if (step.action == "rest"_L1) { step.first.point = QCursor::pos() + QPoint(QCursor::pos().x() % 2 ? -1 : 1, 0); }
    return step;
}

} // namespace stress
