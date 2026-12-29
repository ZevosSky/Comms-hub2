/**
 * @file ScreenSize.cpp
 * @brief See ScreenSize.h.
 */
#include "ScreenSize.h"

#include "../Screens.h"

#include <QProcess>
#include <QSet>

#include <optional>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace Qt::StringLiterals;

namespace stress
{

#ifdef Q_OS_WIN

bool setScreenSize(QSize size)
{
    DEVMODEW mode {};
    mode.dmSize = sizeof(mode);
    mode.dmPelsWidth = DWORD(size.width());
    mode.dmPelsHeight = DWORD(size.height());
    mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    return ChangeDisplaySettingsW(&mode, 0) == DISP_CHANGE_SUCCESSFUL;
}

bool startWithScreenSize(QSize size)
{
    return setScreenSize(size);
}

void restoreScreenSize()
{
    ChangeDisplaySettingsW(nullptr, 0);
}

#else

namespace
{

QSize s_first;
QString s_firstMode;                                        ///< As xrandr calls it.

bool askXrandr(QSize size)
{
    // Xvfb knows one mode only, so a new one is described first; how often it refreshes means nothing there.
    static QSet<QString> described;
    const QString output = QGuiApplication::primaryScreen()->name();
    const QString mode = u"stress-%1x%2"_s.arg(size.width()).arg(size.height());
    const auto run = [](const QStringList& arguments)
    {
        QProcess xrandr;
        xrandr.setStandardErrorFile(QProcess::nullDevice());
        xrandr.start(u"xrandr"_s, arguments);
        return xrandr.waitForFinished(3000) && xrandr.exitCode() == 0 ? std::optional(QString::fromLocal8Bit(xrandr.readAllStandardOutput())) : std::nullopt;
    };
    if (s_firstMode.isEmpty())
    {
        // "   1920x1080     60.00*+"
        for (const QString& line : run({ u"--query"_s }).value_or(QString()).split(u'\n')) { if (line.contains(u'*')) { s_firstMode = line.simplified().section(u' ', 0, 0); } }
    }
    if (s_firstMode == u"%1x%2"_s.arg(size.width()).arg(size.height())) { return run({ u"--output"_s, output, u"--mode"_s, s_firstMode }).has_value(); }
    if (!described.contains(mode))
    {
        const auto number = [](int value) { return QString::number(value); };
        const int w = size.width(), h = size.height();
        run({ u"--newmode"_s, mode, u"60"_s, number(w), number(w + 8), number(w + 16), number(w + 32), number(h), number(h + 2), number(h + 4), number(h + 8) });
        run({ u"--addmode"_s, output, mode });
        described.insert(mode);
    }
    return run({ u"--output"_s, output, u"--mode"_s, mode }).has_value();
}

} // namespace

bool setScreenSize(QSize size)
{
    QScreen* const screen = QGuiApplication::primaryScreen();
    if (!screen) { return false; }
    if (s_first.isEmpty()) { s_first = screen->size(); }
    if (screens::set({ { screen->name(), QRect(QPoint(0, 0), size) } })) { return true; }
    return QGuiApplication::platformName() == "xcb"_L1 && askXrandr(size);
}

bool startWithScreenSize(QSize size)
{
    s_first = size;
    return setScreenSize(size);
}

void restoreScreenSize()
{
    if (!s_first.isEmpty()) { setScreenSize(s_first); }
}

#endif

} // namespace stress
