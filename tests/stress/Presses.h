/**
 * @file Presses.h
 * @brief One press does its job, exactly once. Every event that reaches a button is looked at from both sides: what the
 *        button is for, what the program's settings were before and what they are after.
 *
 * Where the program leaves a press out on purpose, the reason has a name here, and it only counts when its own conditions
 * hold. There is no "it may be ignored" without one.
 */
#pragma once

#include "Trace.h"

#include "core/Types.h"

#include <QAbstractButton>
#include <QElapsedTimer>
#include <QEvent>
#include <QHash>
#include <QList>
#include <QMap>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QWidget>

#include <functional>
#include <optional>
#include <utility>

namespace hub
{
class HubApp;
}

namespace stress
{

class Pages;

class Presses
{
public:
    Presses(std::function<hub::HubApp*()> hub, const Pages& pages);

    /** Called for every event of the program, from QApplication::notify(). `send` delivers it. */
    bool deliver(QObject* receiver, QEvent* event, const std::function<bool()>& send);
    /** Somebody types into this field. Until the next call the keyboard has to stay there. Null: no longer. */
    void watchTyping(QWidget* field);
    /** At rest: whether anything of what a press can change has changed once more, by itself, since the last press. */
    void compareSince();
    /** Something else is about to happen that may change it. */
    void forgetSince() { m_since.reset(); }
    /** Whether compareSince() has anything to compare with. What a press does at once is looked at in any case. */
    void rememberPresses(bool on)
    {
        m_remembers = on;
        forgetSince();
    }
    /**
     * This app was told to hide. Its page is asked first, so it can go a moment later, and a press that comes in between has nothing to do with
     * it. Holds for one time, and for exactly what hiding changes.
     */
    void hidesLater(const QString& app) { m_hiding.insert(app); }
    /** Whatever was told to hide by now is not awaited any more. */
    void forgetHiding() { m_hiding.clear(); }
    /** Whether the main window was asked to close since the last call. */
    bool takeCloseAsked() { return std::exchange(m_closeAsked, false); }
    /** A link was handed to the system. */
    void linkOpened()
    {
        ++m_links;
        m_linksAt.append(m_clock.elapsed());
    }

    /** What came of the presses since the last call. */
    struct Tally
    {
        int arrived = 0;                                    ///< Presses of the left button that reached a window of ours.
        int onButtons = 0;                                  ///< Those that reached a button.
        int clicks = 0;                                     ///< Of a button, with the mouse or a key.
        int jobs = 0;                                       ///< Clicks that did what they are for.
        int same = 0;                                       ///< Clicks that asked for what was so already.
        int windowsChanged = 0;                             ///< Windows that came or went.
        QMap<QString, int> leftOut;                         ///< By the name of the rule.
        QMap<QString, int> jobsOf;                          ///< The same as `jobs`, by the button's name.
    };
    const Tally& tally() const { return m_tally; }
    Tally take();
    QList<Complaint> takeComplaints();

private:
    /** Everything a press can change at once. */
    struct Facts
    {
        QList<hub::Service> services;
        hub::Settings settings;
        bool panel = false;
        bool find = false;
        QMap<QString, int> asked;                           ///< Of pages, and links that were opened.
        bool operator==(const Facts&) const = default;
    };
    class Foretell;

    static QString changes(const Facts& wanted, const Facts& found);
    static void hide(Facts& facts, const QString& app);

    Facts facts() const;
    /** Changes `facts` to what they should be after a click on this button. False: that cannot be told, or not at once. */
    bool foresee(const QAbstractButton& button, Facts& facts) const;
    QString excuseForPress(const QAbstractButton& button, const QEvent& event, bool isTooEarly) const;
    QString excuseForClick(const QAbstractButton& button, const Facts& wanted) const;
    void watchPress(QAbstractButton& button, QEvent* event, bool isTooEarly, const std::function<bool()>& send, bool* result);
    void watchClick(QAbstractButton& button, QEvent* event, const std::function<bool()>& send, bool* result);
    void watchRows(const QObject* receiver, const QEvent* event);
    void noteRows(const QWidget& window);
    /** Notes for each press whether it goes on with a row of clicks that began on something else. */
    void watchSeries(const QWidget& receiver, const QMouseEvent& press);
    /** Whether the event is for a question that takes nothing yet. */
    bool watchQuestions(const QObject* receiver, const QEvent* event);
    void complain(const QString& rule, const QString& text) { m_complaints.append({ rule, text }); }

    std::function<hub::HubApp*()> m_hub;
    const Pages& m_pages;
    QElapsedTimer m_clock;
    qint64 m_rowsMovedAt = -100000;                         ///< In the panel: a row came to another place.
    qint64 m_panelNewAt = -100000;
    QPointer<const QWidget> m_panel;                        ///< The last one that was shown.
    bool m_hasPanelLeft = false;                            ///< It was closed, or went with its window.
    QHash<QString, QRect> m_rowPlaces;                      ///< In the window, when the last press came.
    qint64 m_rowTakenAt = -100000;                          ///< A command was pressed that takes its own row away.
    qint64 m_settingsLedAt = -100000;                       ///< "Go to the settings" was pressed, and the rows slide.
    qint64 m_focusLedAt = -100000;                          ///< The keyboard is on another row than before.
    QHash<const QObject*, qint64> m_quietSince;             ///< Questions: when they came, or last swallowed something.
    /** Clicks that follow each other like those of a double click. */
    struct Series
    {
        QPointer<const QWidget> owner;                      ///< The button or the menu on which it began. Null as well if it was neither.
        QString name;
        QString message;                                    ///< The one that the button belongs to.
        QPoint place;
        quint64 time = 0;                                   ///< Both of the last press.
        bool isDown = true;                                 ///< It has not been released yet.
        bool isElsewhere = false;                           ///< The last press hit something else.
    };
    Series m_series;
    QSet<const QObject*> m_unseen;                          ///< Questions that were shown and not painted yet.
    QSet<const QObject*> m_unsure;                          ///< Questions that got something just when they began to take it.
    std::optional<Facts> m_since;                           ///< As the last press has left everything.
    QString m_sinceWhat;                                    ///< The button of that press.
    bool m_remembers = true;
    QSet<QString> m_hiding;                                 ///< Apps that were told to hide and were still there at the last press.
    quint64 m_turn = 0;                                     ///< Counts looked-at events, to notice one inside another.
    int m_links = 0;
    QList<qint64> m_linksAt;                                ///< When.
    bool m_closeAsked = false;
    QPointer<QWidget> m_typesInto;
    QString m_typesName;                                    ///< What that field is called.
    QPointer<QWidget> m_typesIn;                            ///< The window of that field when it began.
    QMetaObject::Connection m_typing;
    Tally m_tally;
    QList<Complaint> m_complaints;
};

} // namespace stress
