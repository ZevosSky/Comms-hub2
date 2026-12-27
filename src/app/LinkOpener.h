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
    };
    using Launch = std::function<bool(const QUrl&)>;

    /** `launch` hands an address to the system. Tests replace it; empty means QDesktopServices. */
    LinkOpener(Prompts& prompts, Launch launch, QObject* parent = nullptr);

    /** At most 3 links per source in 5 s, 3 questions per source in a minute, and one question at a time. */
    Outcome open(const QUrl& url, const Context& context);

signals:
    void refused(const QString& message); ///< A blocked link, at most one message in 4 s.

private:
    Prompts& m_prompts;
    Launch m_launch;
    RateLimiter m_opens { 3, 5000 };
    RateLimiter m_questions { 3, 60000 };
    RateLimiter m_notices { 1, 4000 };
    bool m_asking = false;
};

} // namespace hub
