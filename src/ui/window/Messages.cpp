/**
 * @file Messages.cpp
 * @brief See Messages.h.
 */
#include "ui/window/Messages.h"

#include "ui/Format.h"
#include "ui/Theme.h"

#include <QDeadlineTimer>

#include <algorithm>

namespace hub
{

namespace
{

constexpr int InfoMs = 4000;
constexpr int ErrorMs = 10000;
constexpr qsizetype MaximumEntries = 4;

qint64 monotonicMs()
{
    return QDeadlineTimer::current().deadline();
}

} // namespace

Messages::Messages(QWidget* window) : QObject(window), m_window(window)
{
    m_expiry.setSingleShot(true);
    connect(&m_expiry, &QTimer::timeout, this, [this]
    {
        const qint64 now = monotonicMs();
        m_entries.removeIf([now](const Entry& entry) { return entry.expiresAt <= now; });
        refresh();
    });
}

qsizetype Messages::currentIndex() const
{
    for (qsizetype index = m_entries.size() - 1; index >= 0; --index)
    {
        if (m_entries.at(index).tone == Tone::Error) { return index; }
    }
    return m_entries.size() - 1;
}

std::optional<Message> Messages::current() const
{
    const qsizetype index = currentIndex();
    if (index < 0) { return std::nullopt; }
    const Entry& entry = m_entries.at(index);
    return Message { entry.text, entry.tone, format::singleLine(entry.action.label, 40) };
}

QString Messages::text() const
{
    const qsizetype index = currentIndex();
    return index < 0 ? QString() : m_entries.at(index).text;
}

void Messages::show(const QString& text, Tone tone, const StatusAction& action, const QString& about)
{
    const QString line = format::singleLine(text);
    if (line.isEmpty()) { return; }
    m_entries.removeIf([&](const Entry& entry) { return (entry.text == line && entry.tone == tone) || (!about.isEmpty() && entry.about == about); });
    const bool lasting = tone == Tone::Error || !action.label.isEmpty();
    m_entries.append({ line, tone, action, about, monotonicMs() + (lasting ? ErrorMs : InfoMs) });
    if (m_entries.size() > MaximumEntries) { m_entries.removeFirst(); }
    refresh();
    theme::announce(m_window, line, tone == Tone::Error);
}

void Messages::accept()
{
    const qsizetype index = currentIndex();
    if (index < 0) { return; }
    const StatusAction action = m_entries.at(index).action;
    dismiss();                                              // First: what runs may show the next message.
    if (action.run) { action.run(); }
}

void Messages::dismiss()
{
    const qsizetype index = currentIndex();
    if (index < 0) { return; }
    m_entries.removeAt(index);
    refresh();
}

void Messages::refresh()
{
    if (m_entries.isEmpty()) { m_expiry.stop(); }
    else
    {
        const qint64 next = std::ranges::min(m_entries, {}, &Entry::expiresAt).expiresAt;
        m_expiry.start(int(std::max<qint64>(1, next - monotonicMs())));
    }
    emit changed();
}

} // namespace hub
