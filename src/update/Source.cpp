/**
 * @file Source.cpp
 * @brief The constants behind the updates.
 */
#include "update/Source.h"

#include <QRegularExpression>
#include <QVersionNumber>

namespace hub::update
{

using namespace Qt::StringLiterals;

namespace
{

// "-": nobody has written it down yet. Then nothing is proven, and release.yml stops and says which number belongs here.
constexpr auto RepositoryId = "1513477487";

const char* const builtIn[] = {
#include "update/authorities.inc"
};

#ifdef COMMSHUB_UPDATE_TEST
#include "TestSource.inc"
#endif

} // namespace

const Source& Source::ours()
{
    static const Source source = []()
    {
        Source ours;
        ours.latest = QUrl(u"https://api.github.com/repos/ZevosSky/Comms-hub2/releases/latest"_s);
        ours.downloads = u"https://github.com/ZevosSky/Comms-hub2/releases/download/"_s;
        ours.hosts = { u"github.com"_s, u"*.githubusercontent.com"_s };
        ours.repository = "ZevosSky/Comms-hub2";
        ours.repositoryId = RepositoryId;
        ours.workflow = ".github/workflows/release.yml";
        ours.environment = "release";
        for (const char* authority : builtIn) { ours.authorities.append(QByteArray::fromBase64(authority)); }
#ifdef COMMSHUB_UPDATE_TEST
        ours.latest = QUrl(QLatin1StringView(TestAddress) + "/latest"_L1);
        ours.downloads = QLatin1StringView(TestAddress) + "/download/"_L1;
        ours.hosts = { u"127.0.0.1"_s };
        ours.repositoryId = "1";
        ours.authorities = { QByteArray::fromHex(TestAuthority) };
        ours.isTest = true;
        ours.mark = "TEST UPDATES"_L1;
#endif
        return ours;
    }();
    return source;
}

bool isVersion(const QString& text)
{
    // \A and \z, because $ also fits before a line feed at the end.
    static const QRegularExpression pattern(uR"(\A(?:0|[1-9][0-9]{0,5})(?:\.(?:0|[1-9][0-9]{0,5})){2}\z)"_s);
    return pattern.match(text).hasMatch();
}

bool isNewer(const QString& version, const QString& than)
{
    return isVersion(version) && isVersion(than) && QVersionNumber::fromString(version) > QVersionNumber::fromString(than);
}

QString fileName(Package package, const QString& version)
{
    if (!isVersion(version)) { return {}; }
    switch (package)
    {
    case Package::WindowsInstaller: return u"Comms-Hub-Native-Setup.exe"_s;
    case Package::Archive: return "comms-hub-native-"_L1 + version + "-linux-x86_64.tar.xz"_L1;
    case Package::Deb: return "comms-hub-native_"_L1 + version + "_amd64.deb"_L1;
    case Package::Rpm: return "comms-hub-native-"_L1 + version + "-1.x86_64.rpm"_L1;
    }
    return {};
}

QUrl addressOf(const QString& file, const QString& version, const Source& source)
{
    return isVersion(version) ? QUrl(source.downloads + u'v' + version + u'/' + file, QUrl::StrictMode) : QUrl();
}

} // namespace hub::update
