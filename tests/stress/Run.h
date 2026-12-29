/**
 * @file Run.h
 * @brief One run from its first step to the end of the program. A program that is asked to quit in between ends as it always
 *        does, and is started again.
 */
#pragma once

#include "Dice.h"
#include "Life.h"
#include "LoopWatch.h"
#include "Presses.h"
#include "State.h"
#include "Step.h"
#include "Trace.h"
#include "Wait.h"
#include "World.h"
#include "input/Input.h"
#include "pages/Pages.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

namespace stress
{

struct RunOptions
{
    quint64 seed = 1;
    int steps = 200;
    int seconds = 0;                                        ///< 0: only the steps count.
    bool web = false;                                       ///< Real pages in the engine of this build.
    bool system = false;                                    ///< The mouse and the keyboard of the system.
    bool ownScreen = false;                                 ///< Its size may be changed.
    int blockedMs = 0;                                      ///< Longer than this the event loop must not be busy. 0: only noted.
    int hangMs = 20000;
    int pictureEvery = 25;                                  ///< Steps. 0: only when something is wrong.
    QString folder {};                                      ///< For the trace, the pictures and the program's data.
    QString theme {};                                       ///< Empty: by the seed.
    std::optional<bool> dark {};
    std::optional<bool> update {};                          ///< A new version is prepared and only waits for the restart.
    bool isEncrypted = false;                               ///< The sign-ins, from the start on.
    bool tour = false;                                      ///< Each control in its turn, `count` times every `every` ms. See Tour.h.
    int count = 0;
    int every = 0;
    QList<Step> script {};                                  ///< Exactly these steps instead of new ones.
};

class Run : public QObject
{
    Q_OBJECT

public:
    Run(RunOptions options, double* textScale);
    ~Run() override;

    /** False, with a reason, when it cannot begin. */
    bool prepare(QString* problem);
    /** Returns how many complaints there were. */
    int exec();
    Presses& presses() { return *m_presses; }

private:
    /** What a step brought to light. */
    struct Findings
    {
        QList<Complaint> complaints;
        QStringList notes;                                  ///< What the driver did by itself, for example on the way home.
        QJsonObject seen;                                   ///< What was on the screen when something was wrong. See look().
    };

    hub::HubApp* hub() const { return m_life ? m_life->hub() : nullptr; }
    bool goesOn() const;

    // All of these wait without blocking.
    Task run();
    Task play(Step step, Findings& findings);
    Task untilRest(Findings& findings);
    Task check(Findings& findings);
    Task goHome(Findings& findings);
    Task fetchBack(Findings& findings);
    Task countAtHome(Findings& findings, bool isHome);
    Task fitIntoScreen(Findings& findings, QString before);
    Task quit();

    void spamEnds(const Step& step, const QString& hit, std::optional<bool> before, Findings& findings);
    void happen(const Step& step);
    void compose(const QString& text);
    void keep(Findings& findings, const QImage& evidence);
    void look(Findings& findings);
    QString under(QPoint point) const;
    void write(const Step& step, Findings& findings);

    const RunOptions m_options;
    double* m_textScale;
    // Each of these uses those above it.
    std::unique_ptr<Pages> m_pages;
    std::unique_ptr<Presses> m_presses;
    std::unique_ptr<Life> m_life;
    std::unique_ptr<World> m_world;
    std::unique_ptr<LoopWatch> m_watch;
    std::unique_ptr<Player> m_player;
    Trace m_trace;
    Dice m_dice;
    QElapsedTimer m_clock;
    std::optional<Census> m_home;                           ///< Counted the first time at home in this life.
    QList<qint64> m_heaps;                                  ///< At home, one after the other.
    QSet<QString> m_known;                                  ///< Complaints that were written already: what stays wrong is said once.
    QStringList m_others;                                   ///< The windows of other programs after the last step.
    int m_step = 0;
    int m_complaints = 0;
    Findings m_atQuit;
    QElapsedTimer m_toldToQuit;
    bool m_over = false;
};

} // namespace stress
