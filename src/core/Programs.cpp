/**
 * @file Programs.cpp
 * @brief The table of other programs, and their places between the apps.
 */
#include "core/Programs.h"

#include <QRegularExpression>

#include <algorithm>

namespace hub::programs
{

using namespace Qt::StringLiterals;

namespace
{

constexpr QLatin1StringView Prefix = "program:"_L1;

constexpr QStringView WeChatWords[] { u"we chat", u"weixin", u"wei xin", u"微信", u"tencent" };
// Version 4 has another name than the ones before it, and takes their place.
constexpr WindowsEntry WeChatWindows[] { { "Weixin"_L1, "Weixin.exe"_L1 }, { "WeChat"_L1, "WeChat.exe"_L1 } };
constexpr QLatin1StringView WeChatDesktop[] { "wechat.desktop"_L1, "com.tencent.WeChat.desktop"_L1 }; // Tencent's packages, Flathub.

/** A folder with its drive, as Windows writes it. Without "..", streams ("x:y") and anything that Windows itself forbids. */
QString localFolder(QString path)
{
    static const QRegularExpression plain(QRegularExpression::anchoredPattern(uR"([A-Za-z]:\\[^\x00-\x1f"*/:<>?|]*)"_s));
    path = path.trimmed();
    if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"')) { path = path.sliced(1, path.size() - 2); }
    while (path.size() > 3 && path.endsWith(u'\\')) { path.chop(1); }
    if (!plain.match(path).hasMatch() || path.split(u'\\').contains(".."_L1)) { return {}; }
    return path;
}

QString folderOf(const QString& file)
{
    return localFolder(file.left(std::max<qsizetype>(0, file.lastIndexOf(u'\\'))) + u'\\');
}

/** The program at the front of a command line. One with spaces is often not in quotes. */
QString programOf(const QString& line)
{
    static const QRegularExpression quoted(uR"x(^\s*"([^"]+)")x"_s);
    static const QRegularExpression bare(uR"(^\s*(.+?\.exe)(?=\s|,|$))"_s, QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = quoted.match(line);
    return match.hasMatch() ? match.captured(1) : bare.match(line).captured(1);
}

} // namespace

std::span<const Program> all()
{
    static const Program programs[] {
        { .key = "wechat"_L1, .name = u"WeChat"_s, .words = WeChatWords, .windows = WeChatWindows, .desktop = WeChatDesktop,
#ifdef Q_OS_WIN
          .page = QUrl(u"https://www.wechat.com/en/"_s) },
#else
          .page = QUrl(u"https://linux.weixin.qq.com/"_s) },
#endif
    };
    return programs;
}

const Program* byKey(QStringView key)
{
    const std::span<const Program> programs = all();
    const auto found = std::ranges::find_if(programs, [&](const Program& program) { return key == program.key; });
    return found == programs.end() ? nullptr : &*found;
}

QString idOf(QAnyStringView key)
{
    return Prefix + key.toString();
}

const Program* byId(QStringView id)
{
    return id.startsWith(Prefix) ? byKey(id.sliced(Prefix.size())) : nullptr;
}

Service picture(const Program& program)
{
    Service service;
    service.id = idOf(program.key);
    service.name = program.name;
    service.icon = u"builtin:"_s + program.key;
    return service;
}

QStringList railOrder(const QStringList& services, const QList<ProgramEntry>& programs)
{
    QStringList order;
    order.reserve(services.size() + programs.size());
    for (qsizetype place = 0; place <= services.size(); ++place)
    {
        const bool isLast = place == services.size();
        for (const ProgramEntry& program : programs)
        {
            if (program.place == place || (isLast && program.place > place)) { order.append(idOf(program.key)); }
        }
        if (!isLast) { order.append(services.at(place)); }
    }
    return order;
}

QList<ProgramEntry> placedBy(const QStringList& order, const QStringList& services, QList<ProgramEntry> programs)
{
    const auto at = [&](const ProgramEntry& program) { return order.indexOf(idOf(program.key)); };
    for (ProgramEntry& program : programs)
    {
        if (at(program) < 0) { continue; }
        const QStringList before = order.first(at(program));
        program.place = int(std::ranges::count_if(services, [&](const QString& service) { return before.contains(service); }));
    }
    std::ranges::stable_sort(programs, [&](const ProgramEntry& a, const ProgramEntry& b) { return at(a) < at(b); });
    return programs;
}

void putInOrder(HubConfig& config, const QStringList& order)
{
    const auto place = [&](const Service& service) { const qsizetype at = order.indexOf(service.id); return at < 0 ? order.size() : at; };
    std::ranges::stable_sort(config.services, [&](const Service& a, const Service& b) { return place(a) < place(b); });
    QStringList services;
    for (const Service& service : std::as_const(config.services)) { services.append(service.id); }
    config.programs = placedBy(order, services, config.programs);
}

QList<ProgramEntry> normalized(const QList<ProgramEntry>& raw, qsizetype services)
{
    QList<ProgramEntry> programs;
    for (const ProgramEntry& entry : raw)
    {
        const bool isTwice = std::ranges::any_of(programs, [&](const ProgramEntry& other) { return other.key == entry.key; });
        if (isTwice || !byKey(entry.key)) { continue; }
        programs.append({ entry.key, std::clamp(entry.place, 0, int(services)) });
    }
    std::ranges::stable_sort(programs, {}, &ProgramEntry::place);
    return programs;
}

QStringList installFolders(const QString& location, const QString& icon, const QString& uninstaller)
{
    QStringList folders { localFolder(location), folderOf(programOf(icon)), folderOf(programOf(uninstaller)) };
    folders.removeAll(QString());
    folders.removeDuplicates();
    return folders;
}

} // namespace hub::programs
