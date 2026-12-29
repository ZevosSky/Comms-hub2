/**
 * @file LastOpened.cpp
 * @brief See LastOpened.h.
 */
#include "engine/common/LastOpened.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSaveFile>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

Q_LOGGING_CATEGORY(signIns, "hub.signins", QtInfoMsg)

constexpr qint64 MaxBytes = 64 * 1024 * 1024;
constexpr auto Group = "profile"_L1;
constexpr auto List = "last_active_profiles"_L1;

} // namespace

/** Not written anew from what was read: Qt would write numbers in another way than Edge, and nobody has looked at everything in there. */
std::optional<QByteArray> withoutLastOpened(const QByteArray& localState)
{
    QJsonObject wanted = QJsonDocument::fromJson(localState).object();
    QJsonObject group = wanted.value(Group).toObject();
    if (group.value(List).toArray().isEmpty()) { return std::nullopt; }
    group.insert(List, QJsonArray());
    wanted.insert(Group, group);

    const QByteArray name = '"' + QByteArray(List.data(), List.size()) + '"';
    for (qsizetype at = localState.indexOf(name); at >= 0; at = localState.indexOf(name, at + 1))
    {
        const qsizetype from = localState.indexOf('[', at);
        const qsizetype to = localState.indexOf(']', from);
        if (from < 0 || to < 0) { break; }
        QByteArray changed = localState;
        changed.remove(from + 1, to - from - 1);
        // The same words may stand elsewhere, or a bracket in a name.
        if (QJsonDocument::fromJson(changed).object() == wanted) { return changed; }
    }
    return std::nullopt;
}

void forgetLastOpened(const QString& userDataFolder)
{
    const QString name = userDataFolder + u"/EBWebView/Local State"_s;
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly) || file.size() > MaxBytes)
    {
        qCDebug(signIns).noquote() << "What the last browser had open can't be read:" << file.errorString();
        return;
    }
    const QByteArray before = file.readAll();
    const bool isWhole = file.error() == QFileDevice::NoError && before.size() == file.size();
    file.close();
    const std::optional<QByteArray> after = isWhole ? withoutLastOpened(before) : std::nullopt;
    if (!after)
    {
        const qsizetype at = before.indexOf(List.data());
        qCDebug(signIns) << "The last browser has left nothing open:" << (at < 0 ? QByteArray("no list") : before.sliced(at, std::min<qsizetype>(before.size() - at, 60)));
        return;
    }
    QSaveFile changed(name);
    const bool isDone = changed.open(QIODevice::WriteOnly) && changed.write(*after) == after->size() && changed.commit();
    qCInfo(signIns).noquote() << "The last browser was ended by force. The list of what it had open"
                              << (isDone ? u"is empty now"_s : u"stays, it can't be written: "_s + changed.errorString());
}

} // namespace hub
