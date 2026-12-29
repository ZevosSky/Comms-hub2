/**
 * @file Step.cpp
 * @brief Steps to JSON and back. What has its usual value is left out, so that a trace stays readable.
 */
#include "Step.h"

#include <QJsonArray>

using namespace Qt::StringLiterals;

namespace stress
{

namespace
{

QJsonArray pair(const QPoint& point) { return { point.x(), point.y() }; }
QPoint pointFrom(const QJsonValue& value) { return { value.toArray().at(0).toInt(), value.toArray().at(1).toInt() }; }

QJsonObject toJson(const Target& target)
{
    QJsonObject json { { "point"_L1, pair(target.point) } };
    if (target.isNamed())
    {
        json.insert("control"_L1, target.control);
        json.insert("within"_L1, pair(target.within));
    }
    return json;
}

Target targetFrom(const QJsonObject& json)
{
    Target target;
    target.control = json.value("control"_L1).toString();
    if (json.contains("within"_L1)) { target.within = pointFrom(json.value("within"_L1)); }
    target.point = pointFrom(json.value("point"_L1));
    return target;
}

} // namespace

QJsonObject toJson(const Step& step)
{
    QJsonObject json { { "action"_L1, step.action } };
    const auto number = [&](QLatin1StringView key, int value, int usual) { if (value != usual) { json.insert(key, value); } };
    const auto text = [&](QLatin1StringView key, const QString& value) { if (!value.isEmpty()) { json.insert(key, value); } };
    number("pause"_L1, step.pause, 0);
    if (step.first.isNamed() || !step.first.point.isNull()) { json.insert("first"_L1, toJson(step.first)); }
    if (step.second.isNamed() || !step.second.point.isNull()) { json.insert("second"_L1, toJson(step.second)); }
    number("count"_L1, step.count, 1);
    number("every"_L1, step.every, 0);
    number("button"_L1, step.button, 1);
    number("hold"_L1, step.hold, 0);
    if (!step.way.isEmpty())
    {
        QJsonArray way;
        for (const QPoint& point : step.way) { way.append(pair(point)); }
        json.insert("way"_L1, way);
    }
    if (!step.keys.isEmpty()) { json.insert("keys"_L1, QJsonArray::fromStringList(step.keys)); }
    text("text"_L1, step.text);
    text("event"_L1, step.event);
    number("after"_L1, step.after, 0);
    text("app"_L1, step.app);
    number("value"_L1, step.value, 0);
    return json;
}

Step stepFromJson(const QJsonObject& json)
{
    Step step;
    step.action = json.value("action"_L1).toString();
    step.pause = json.value("pause"_L1).toInt();
    step.first = targetFrom(json.value("first"_L1).toObject());
    step.second = targetFrom(json.value("second"_L1).toObject());
    step.count = json.value("count"_L1).toInt(1);
    step.every = json.value("every"_L1).toInt();
    step.button = json.value("button"_L1).toInt(1);
    step.hold = json.value("hold"_L1).toInt();
    for (const QJsonValue& point : json.value("way"_L1).toArray()) { step.way.append(pointFrom(point)); }
    for (const QJsonValue& key : json.value("keys"_L1).toArray()) { step.keys.append(key.toString()); }
    step.text = json.value("text"_L1).toString();
    step.event = json.value("event"_L1).toString();
    step.after = json.value("after"_L1).toInt();
    step.app = json.value("app"_L1).toString();
    step.value = json.value("value"_L1).toInt();
    return step;
}

} // namespace stress
