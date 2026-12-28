/**
 * @file LinkOpener.h
 * @brief The only way a link leaves the app. Port of createExternalOpener in electron/linkPolicy.js.
 */
#pragma once

#include "core/RateLimiter.h"

#include <QObject>
#include <QPointer>
#include <QUrl>
#include <QWidget>

#include <functional>

namespace hub
{

/** Hands an address or a folder to the program that the desktop has for it. That program gets none of the files we have open. */
bool openOutside(const QUrl& url);

class Prompts;

class LinkOpener : public QObject
{
    Q_OBJECT

public:
    enum class Outcome { Opened, Asking, Blocked, Dropped, Failed };
    struct Context
    {
        QString source;            ///< Who asks; each source has its own limits.
        QString appName;           ///< Shown in the question. Empty: Comms Hub itself.
        QPointer<QWidget> parent;  ///< Window to show the question over. May be null.
        bool clicked = false;      ///< Somebody clicked for just this link. Then there is more room.
    };
    using Launch = std::function<bool(const QUrl&)>;

    /** `launch` hands an address to the system. Tests replace it; empty means openOutside(). */
    LinkOpener(Prompts& prompts, Launch launch, QObject* parent = nullptr);

    /** At most 3 links per source in 5 s, or 10 with a click; 3 questions per source in a minute, and one at a time. */
    Outcome open(const QUrl& url, const Context& context);

signals:
    void refused(const QString& message); ///< A blocked link or one click too many, each at most once in 4 s.

private:
    Outcome drop(const QString& message);

    Prompts& m_prompts;
    Launch m_launch;
    RateLimiter m_opens { 3, 5000 };
    RateLimiter m_clicks { 10, 5000 };
    RateLimiter m_questions { 3, 60000 };
    RateLimiter m_notices { 1, 4000 };
    bool m_asking = false;
};

} // namespace hub
