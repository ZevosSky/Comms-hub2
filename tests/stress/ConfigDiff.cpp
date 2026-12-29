/**
 * @file ConfigDiff.cpp
 * @brief See ConfigDiff.h.
 */
#include "ConfigDiff.h"

#include "core/ConfigStore.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

QString differences(const HubConfig& wanted, const HubConfig& found)
{
    const QJsonObject a = configToJson(wanted);
    const QJsonObject b = configToJson(found);
    QStringList list;
    const auto compare = [&](const auto& self, const QString& path, const QJsonValue& left, const QJsonValue& right) -> void
    {
        if (left == right) { return; }
        if (left.isObject() && right.isObject())
        {
            const QStringList keys = left.toObject().keys() + right.toObject().keys();
            for (const QString& key : QSet<QString>(keys.cbegin(), keys.cend())) { self(self, path + u'.' + key, left.toObject().value(key), right.toObject().value(key)); }
            return;
        }
        if (left.isArray() && right.isArray() && left.toArray().size() == right.toArray().size())
        {
            for (qsizetype i = 0; i < left.toArray().size(); ++i) { self(self, path + u'.' + QString::number(i), left.toArray().at(i), right.toArray().at(i)); }
            return;
        }
        const auto word = [](const QJsonValue& value) { return value.isUndefined() ? u"left out"_s : QString::fromUtf8(QJsonDocument(QJsonObject { { u"v"_s, value } }).toJson(QJsonDocument::Compact)).sliced(5).chopped(1); };
        list.append(u"%1 should be %2 and is %3"_s.arg(path.mid(1), word(left), word(right)));
    };
    compare(compare, {}, a, b);
    list.sort();
    return list.join(u"; "_s).left(400);
}

} // namespace stress
