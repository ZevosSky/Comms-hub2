/**
 * @file ThemeHost.h
 * @brief Owns the active theme and the table of all themes, and follows the system's colours and text size.
 *
 * Make one right after the QApplication and keep it as long as there are widgets. It sets the application's style,
 * palette, font and style sheet, and asks Qt for light or dark, which the page engines follow.
 */
#pragma once

#include "ui/Theme.h"

#include <QObject>
#include <QSet>

#include <functional>
#include <vector>

namespace hub
{

class ThemeHost : public QObject
{
    Q_OBJECT

public:
    /** `textScale` is asked whenever the system's font may have changed. Tests pass their own, and other themes. */
    explicit ThemeHost(std::function<double()> textScale = &ThemeHost::systemTextScale, std::vector<ThemeEntry> themes = ThemeHost::table());
    ~ThemeHost() override;

    static ThemeHost& instance();                               ///< The one that exists.
    static const std::vector<ThemeEntry>& table();              ///< Every theme of the program. The first is the default.
    static double systemTextScale();

    /** Changes the look at once: every view of the old theme is gone when this returns. Not from inside a view. */
    void apply(const Settings& settings);
    /**
     * The same as soon as the event loop runs again. Safe from a click on the thing that is about to go. The pages hear of
     * light and dark first: they take longer than the windows, and one after the other can be seen.
     */
    void applyLater(const Settings& settings);

    const std::vector<ThemeEntry>& themes() const { return m_themes; } ///< To choose from.
    const Theme& theme() const { return *m_theme; }
    const QString& themeId() const { return m_id; }

signals:
    /** Windows make their views again. The old theme still exists, but theme::current() is the new one already. */
    void changed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void follow(const Settings& settings);                      ///< Notes what is wanted, and tells Qt whether that is light or dark.
    void refresh();                                             ///< Makes a new theme if what it was made for has changed.
    void install(const Theme& theme);                           ///< Application palette, font and style sheet.

    const std::vector<ThemeEntry> m_themes;
    std::function<double()> m_textScale;
    std::unique_ptr<Theme> m_theme;
    QString m_id;                                               ///< Of m_theme: one of the table.
    QString m_wantedId;
    Appearance m_appearance = Appearance::System;
    QHash<QString, int> m_fonts;                                ///< Loaded font files and Qt's number for each.
    bool m_busy = false;
    bool m_missed = false;                                      ///< Something changed meanwhile.
    bool m_waits = false;                                       ///< applyLater() has told the pages, and the windows follow.
};

} // namespace hub
