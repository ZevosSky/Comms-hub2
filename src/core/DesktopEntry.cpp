/**
 * @file DesktopEntry.cpp
 * @brief The Desktop Entry Specification, as far as starting one program without a file needs it.
 */
#include "core/DesktopEntry.h"

#include <QHash>
#include <QStringTokenizer>

namespace hub
{

using namespace Qt::StringLiterals;

namespace
{

/** The escapes that every text value may have. The quotes of "Exec" have their own rules, which come after these. */
QString plainText(QStringView value)
{
    QString text;
    text.reserve(value.size());
    for (qsizetype i = 0; i < value.size(); ++i)
    {
        if (value[i] != u'\\' || i + 1 == value.size())
        {
            text += value[i];
            continue;
        }
        const QChar next = value[++i];
        if (next == u's') { text += u' '; }
        else if (next == u'n') { text += u'\n'; }
        else if (next == u't') { text += u'\t'; }
        else if (next == u'r') { text += u'\r'; }
        else if (next == u'\\') { text += u'\\'; }
        else { (text += u'\\') += next; }
    }
    return text;
}

struct Values
{
    QHash<QString, QString> values;     ///< As they stand in the file.
    QString name;                       ///< For "%c".
};

std::optional<Values> entryOf(const QByteArray& bytes)
{
    const QString text = QString::fromUtf8(bytes);
    Values found;
    bool isInside = false;
    bool hasBegun = false;
    for (QStringView line : QStringTokenizer(text, u'\n'))
    {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith(u'#')) { continue; }
        if (line.startsWith(u'['))
        {
            isInside = !hasBegun && line == "[Desktop Entry]"_L1;
            hasBegun = hasBegun || isInside;
            continue;
        }
        const qsizetype equals = line.indexOf(u'=');
        if (!isInside || equals < 1) { continue; }
        found.values.insert(line.first(equals).trimmed().toString(), line.sliced(equals + 1).trimmed().toString());
    }
    if (!hasBegun) { return std::nullopt; }
    found.name = plainText(found.values.value(u"Name"_s));
    return found;
}

/** Puts the place holder's text at the end of `word`. False: no such holder exists, and the line cannot be trusted. */
bool putCode(QChar code, const QString& name, const QString& file, QString& word)
{
    if (code == u'%') { word += u'%'; }
    else if (code == u'c') { word += name; }
    else if (code == u'k') { word += file; }
    else if (!u"fFuUidDnNvm"_s.contains(code)) { return false; } // Files, addresses and the icon: there are none to give.
    return true;
}

/** Empty: the line breaks the rules. */
QStringList commandOf(const QString& line, const QString& name, const QString& file)
{
    QStringList command;
    QString word;
    bool isWord = false;                                    // An argument has begun. "" is one too, "%U" alone is none.
    QChar quote;                                            // The one that is open. '...' the specification does not know, but desktops do.
    for (qsizetype i = 0; i < line.size(); ++i)
    {
        const QChar letter = line[i];
        if (quote.isNull() ? letter == u'"' || letter == u'\'' : letter == quote)
        {
            quote = quote.isNull() ? letter : QChar();
            isWord = true;
        }
        else if (quote != u'\'' && letter == u'\\')
        {
            if (++i == line.size()) { return {}; }
            word += line[i];
            isWord = true;
        }
        else if (quote.isNull() && (letter == u' ' || letter == u'\t'))
        {
            if (isWord) { command.append(word); }
            word.clear();
            isWord = false;
        }
        else if (letter == u'%')
        {
            const qsizetype before = word.size();
            if (++i == line.size() || !putCode(line[i], name, file, word)) { return {}; }
            isWord = isWord || word.size() > before;
        }
        else if (letter == u'\n' || letter == u'\r' || letter.isNull()) { return {}; }
        else
        {
            word += letter;
            isWord = true;
        }
    }
    if (!quote.isNull()) { return {}; }
    if (isWord) { command.append(word); }
    return command;
}

} // namespace

std::optional<DesktopEntry> readDesktopEntry(const QByteArray& text, const QString& file)
{
    const std::optional<Values> found = entryOf(text);
    if (!found) { return std::nullopt; }
    const QHash<QString, QString>& values = found->values;
    DesktopEntry entry;
    entry.isHidden = values.value(u"Hidden"_s) == "true"_L1;
    if (entry.isHidden) { return entry; }
    if (values.value(u"Type"_s) != "Application"_L1 || values.value(u"Terminal"_s) == "true"_L1) { return std::nullopt; }
    entry.command = commandOf(plainText(values.value(u"Exec"_s)), found->name, file);
    if (entry.command.isEmpty() || entry.command.constFirst().isEmpty() || entry.command.constFirst().contains(u'=')) { return std::nullopt; }
    entry.tryExec = plainText(values.value(u"TryExec"_s));
    entry.folder = plainText(values.value(u"Path"_s));
    return entry;
}

} // namespace hub
