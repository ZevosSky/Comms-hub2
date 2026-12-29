/**
 * @file Pages.h
 * @brief The web pages of a run. Either they are real ones, in the engine of this build and from a server of the driver's
 *        own, or widgets that behave like pages, for runs without a browser. Both do what they are told.
 */
#pragma once

#include "engine/Engine.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <memory>

namespace stress
{

class Pages
{
public:
    virtual ~Pages() = default;

    virtual std::unique_ptr<hub::Engine> makeEngine(const hub::EngineOptions& wishes, QString* problem) = 0;
    virtual QUrl address(const QString& app) const = 0;

    /**
     * What a page can do by itself, by name: "title", "alert", "camera", "screen", "notify", "pop-out", "full screen",
     * "download", "mail", "elsewhere", "sign in", "hang", "crash", "close", "draft", "veto". What needs a click by the rules of
     * the web is done with the next one. Does nothing for an app without a page.
     */
    virtual void tell(const QString& app, const QString& command, int value) = 0;
    virtual void setNetwork(bool up) = 0;

    /** The app whose page this is, as the page itself says. Empty: it does not say yet. */
    virtual QString appOf(hub::WebView& view) const = 0;
    /** How often something was asked of a page: "reload p1", "back p1". Empty where nobody can count it. */
    virtual QHash<QString, int> asked() const { return {}; }
    virtual int alive() const { return -1; }                ///< Pages that exist. -1: unknown.
};

/** Widgets instead of pages. */
std::unique_ptr<Pages> makeFakePages();
/** Real pages. Needs the event loop to serve them. Null, with a reason, when no port is free. */
std::unique_ptr<Pages> makeWebPages(QString* problem);

} // namespace stress
