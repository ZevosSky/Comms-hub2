/**
 * @file LastOpened.cpp
 * @brief See LastOpened.h.
 */
#include "engine/common/LastOpened.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLoggingCategory>
#include <QSaveFile>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

Q_LOGGING_CATEGORY(signIns, "hub.signins", QtInfoMsg)

constexpr qint64 MaxBytes = 64 * 1024 * 1024;
constexpr auto Group = "profile"_L1;
constexpr auto List = "last_active_profiles"_L1;
constexpr auto Last = "last_used"_L1;

/** With nothing between the two characters after this name, if that is the only difference to `text` in `wanted`. */
std::optional<QByteArray> emptied(const QByteArray& text, QLatin1StringView nameOf, char open, char close, const QJsonObject& wanted)
{
    const QByteArray name = '"' + QByteArray(nameOf.data(), nameOf.size()) + '"';
    for (qsizetype at = text.indexOf(name); at >= 0; at = text.indexOf(name, at + 1))
    {
        const qsizetype from = text.indexOf(open, at + name.size());
        const qsizetype to = text.indexOf(close, from + 1);
        if (from < 0 || to < 0) { break; }
        QByteArray changed = text;
        changed.remove(from + 1, to - from - 1);
        // The same words may stand elsewhere, or a bracket in a name.
        if (QJsonDocument::fromJson(changed).object() == wanted) { return changed; }
    }
    return std::nullopt;
}

} // namespace

/** Not written anew from what was read: Qt would write numbers in another way than Edge, and nobody has looked at everything in there. */
std::optional<QByteArray> withoutLastOpened(const QByteArray& localState)
{
    QJsonObject wanted = QJsonDocument::fromJson(localState).object();
    std::optional<QByteArray> text = localState;
    const auto empty = [&](QLatin1StringView name, char open, char close, const QJsonValue& nothing)
    {
        QJsonObject group = wanted.value(Group).toObject();
        const QJsonValue there = group.value(name);
        if (!text || there.type() != nothing.type() || there == nothing) { return; }
        group.insert(name, nothing);
        wanted.insert(Group, group);
        text = emptied(*text, name, open, close, wanted);
    };
    empty(List, '[', ']', QJsonArray());
    empty(Last, '"', '"', QString());
    return text == localState ? std::nullopt : text;
}

bool forgetLastOpened(const QString& userDataFolder)
{
    const QString name = userDataFolder + u"/EBWebView/Local State"_s;
    if (!QFile::exists(name)) { return true; }
    QFile file(name);
    const bool isOpen = file.open(QIODevice::ReadOnly);
    const bool isTooLarge = isOpen && file.size() > MaxBytes;
    const QByteArray before = isOpen && !isTooLarge ? file.readAll() : QByteArray();
    if (!isOpen || (!isTooLarge && (file.error() != QFileDevice::NoError || before.size() != file.size())))
    {
        qCDebug(signIns).noquote() << "What the last browser had open can't be read:" << file.errorString();
        return false;
    }
    file.close();
    const std::optional<QByteArray> after = withoutLastOpened(before);
    if (!after)
    {
        qCDebug(signIns) << "The last browser has left nothing open, or its list is not understood";
        return true;
    }
    QSaveFile changed(name);
    const bool isDone = changed.open(QIODevice::WriteOnly) && changed.write(*after) == after->size() && changed.commit();
    if (isDone) { qCDebug(signIns) << "The next browser does not open by itself what the last one had open"; }
    else { qCDebug(signIns).noquote() << "What the last browser had open can't be forgotten yet:" << changed.errorString(); }
    return isDone;
}

} // namespace hub
