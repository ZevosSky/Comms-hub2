/**
 * @file Step.h
 * @brief One step of a run: everything that is needed to do the same again. It is a part of each line of the trace.
 */
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QPoint>
#include <QString>
#include <QStringList>

namespace stress
{

/** Something to point at. It is looked up by its name when the step begins; without one, or when it is gone, the point counts. */
struct Target
{
    QString control {};                                     ///< A name from Controls.h, or empty.
    QPoint within { 500, 500 };                             ///< The place on what one sees of it, in thousandths.
    QPoint point {};                                        ///< On the screen.
    bool isNamed() const { return !control.isEmpty(); }
};

struct Step
{
    int number = 0;
    int pause = 0;                                          ///< Milliseconds of quiet before it.
    QString action {};                                      ///< See Actions.cpp.
    Target first {};
    Target second {};                                       ///< For two controls in turn, and for a press that ends elsewhere.
    int count = 1;                                          ///< Presses, turns of the wheel or keys.
    int every = 0;                                          ///< Milliseconds from one to the next.
    int button = 1;                                         ///< 1 left, 2 middle, 3 right.
    int hold = 0;                                           ///< Milliseconds a button or a key stays down.
    QList<QPoint> way {};                                   ///< Of a drag, from its first point.
    QStringList keys {};                                    ///< "Ctrl+Tab", one after the other.
    QString text {};                                        ///< To type, to paste or to compose.

    // Something that happens by itself, alone or while the rest of the step is done.
    QString event {};                                       ///< See World.cpp.
    int after = 0;                                          ///< Milliseconds from the start of the step.
    QString app {};
    int value = 0;
};

QJsonObject toJson(const Step& step);
Step stepFromJson(const QJsonObject& json);

} // namespace stress
