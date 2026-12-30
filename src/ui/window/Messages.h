/**
 * @file Messages.h
 * @brief The short messages of a window: at most four wait, errors win and stay longer. Draws nothing.
 *
 * The window owns it, so a message outlives a change of the look. A TitleBarView or BubbleBarView shows current().
 */
#pragma once

#include "ui/Views.h"

#include <QList>
#include <QTimer>

namespace hub
{

class Messages : public QObject
{
    Q_OBJECT

public:
    explicit Messages(QWidget* window);
    void show(const QString& text, Tone tone, const StatusAction& action = {}, const QString& about = {});
    std::optional<Message> current() const;
    QString text() const;                                   ///< Of the present one, or empty.

    void accept();                                          ///< Its button was pressed.
    void dismiss();

signals:
    void changed();

private:
    struct Entry
    {
        QString text;
        Tone tone = Tone::Info;
        StatusAction action;
        QString about;                                      ///< A later one about the same takes its place. Empty: it stands for itself.
        qint64 expiresAt = 0;
    };

    qsizetype currentIndex() const;
    void refresh();

    QWidget* m_window;                                      ///< The parent; screen readers hear the message from it.
    QList<Entry> m_entries;
    QTimer m_expiry { this };                               ///< Single shot, set to the next expiry. Stopped when there is no message.
};

} // namespace hub
