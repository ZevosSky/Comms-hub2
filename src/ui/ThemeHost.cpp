/**
 * @file ThemeHost.cpp
 * @brief The table of themes and the switch between them. See ThemeHost.h.
 */
#include "ui/ThemeHost.h"

#include "boxes/InputTime.h"
#include "ui/Accessible.h"
#include "ui/ClickRow.h"
#include "ui/PointerCare.h"
#include "ui/HubStyle.h"
#include "ui/themes/Themes.h"

#include <QApplication>
#include <QEvent>
#include <QFontDatabase>
#include <QFontInfo>
#include <QPixmapCache>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QStyleHints>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace hub
{

namespace
{
ThemeHost* theInstance = nullptr;
}

const Theme& theme::current()
{
    return ThemeHost::instance().theme();
}

ThemeHost& ThemeHost::instance()
{
    Q_ASSERT_X(theInstance, "ThemeHost", "Make one right after the QApplication.");
    return *theInstance;
}

const std::vector<ThemeEntry>& ThemeHost::table()
{
    static const std::vector<ThemeEntry> themes {
        { QStringLiteral("type"), QStringLiteral("Type"), &createTypeTheme },
        { QStringLiteral("soft"), QStringLiteral("Soft"), &createSoftTheme },
    };
    return themes;
}

double ThemeHost::systemTextScale()
{
    // The size a desktop of today uses for its own text. Smaller fonts of the system do not make ours smaller.
#ifdef Q_OS_WIN
    constexpr double Usual = 12.0;
#else
    constexpr double Usual = 15.0;
#endif
    const double pixels = QFontInfo(QFontDatabase::systemFont(QFontDatabase::GeneralFont)).pixelSize();
    return std::clamp(std::round(pixels / Usual * 20.0) / 20.0, 1.0, 1.5);
}

ThemeHost::ThemeHost(std::function<double()> textScale, std::vector<ThemeEntry> themes)
    : m_themes(std::move(themes)), m_textScale(std::move(textScale))
{
    Q_ASSERT(!theInstance);
    theInstance = this;
    QApplication::setStyle(new HubStyle);                   // The application owns it.
    apply(Settings());                                      // What is shown before the settings are read looks like a first start.
    // The first style sheet gives the application a new style, and with it Qt brings back what the desktop has set for single kinds
    // of widgets: KDE's fonts for menus and tooltips.
    QApplication::setFont(m_theme->font(Text::Body));
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &ThemeHost::refresh);
    qApp->installEventFilter(this);
    new ClickRow(this);
    new PointerCare(this);
    accessible::install();
    InputTime::watch();                                     // Long before the first question.
}

ThemeHost::~ThemeHost()
{
    qApp->setStyleSheet({});
    for (const int font : std::as_const(m_fonts)) { QFontDatabase::removeApplicationFont(font); }
    theInstance = nullptr;
}

void ThemeHost::follow(const Settings& settings)
{
    m_wantedId = settings.theme;
    if (m_appearance != settings.appearance)
    {
        m_appearance = settings.appearance;
        QStyleHints* hints = QGuiApplication::styleHints();
        const QScopedValueRollback busy(m_busy, true); // It answers at once with a signal of its own.
        if (m_appearance == Appearance::System) { hints->unsetColorScheme(); }
        else { hints->setColorScheme(m_appearance == Appearance::Dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light); }
    }
}

void ThemeHost::apply(const Settings& settings)
{
    follow(settings);
    m_waits = false;
    refresh();
}

void ThemeHost::applyLater(const Settings& settings)
{
    QMetaObject::invokeMethod(this, [this, settings]
    {
        m_waits = true;
        follow(settings);
        // What Qt was told goes out with the next events of the window system, and the engine takes one more turn.
        QTimer::singleShot(0, this, [this]
        {
            QMetaObject::invokeMethod(this, [this] { if (std::exchange(m_waits, false)) { refresh(); } }, Qt::QueuedConnection);
        });
    }, Qt::QueuedConnection);
}

void ThemeHost::refresh()
{
    if (m_waits) { return; }                                // It is about to come.
    if (m_busy)
    {
        m_missed = true;
        return;
    }
    const QScopedValueRollback busy(m_busy, true);
    m_missed = false;
    const auto again = qScopeGuard([this] { if (m_missed) { QMetaObject::invokeMethod(this, &ThemeHost::refresh, Qt::QueuedConnection); } });

    // Not every desktop lets Qt change its colour scheme, so the user's choice counts and not what Qt makes of it.
    const bool dark = m_appearance == Appearance::Dark
        || (m_appearance == Appearance::System && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
    const Theme::Setting setting { dark, m_textScale() };
    const auto known = std::ranges::find(m_themes, m_wantedId, &ThemeEntry::id);
    const ThemeEntry& entry = known == m_themes.end() ? m_themes.front() : *known;
    if (m_theme && m_id == entry.id && m_theme->setting() == setting) { return; }

    const std::unique_ptr<Theme> old = std::exchange(m_theme, entry.create(setting));
    m_id = entry.id;
    install(*m_theme);
    emit changed();
    QPixmapCache::clear(); // Signs and icons in the old colours.
}

void ThemeHost::install(const Theme& theme)
{
    const QStringList wanted = theme.fontFiles();
    for (const QString& file : wanted)
    {
        if (m_fonts.contains(file)) { continue; }
        const int font = QFontDatabase::addApplicationFont(file);
        if (font >= 0) { m_fonts.insert(file, font); }
        else { qWarning("The font %s can't be loaded.", qUtf8Printable(file)); }
    }
    for (auto font = m_fonts.begin(); font != m_fonts.end();)
    {
        if (wanted.contains(font.key())) { ++font; continue; }
        QFontDatabase::removeApplicationFont(font.value());
        font = m_fonts.erase(font);
    }
    QApplication::setPalette(theme.palette());
    QApplication::setFont(theme.font(Text::Body));
    qApp->setStyleSheet(theme.styleSheet());
}

bool ThemeHost::eventFilter(QObject* watched, QEvent* event)
{
    // The system's font has changed: Qt tells the application so with this event, whatever font we have set.
    if (watched == qApp && event->type() == QEvent::ThemeChange) { QMetaObject::invokeMethod(this, &ThemeHost::refresh, Qt::QueuedConnection); }
    return false;
}

} // namespace hub
