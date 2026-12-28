/**
 * @file Source.h
 * @brief Where Comms Hub's own updates come from, and what their files are called.
 *
 * All of it is part of the program. No option, setting, variable or answer of a server can change it, or else whoever can write
 * a setting could say whose programs run here.
 */
#pragma once

#include <QByteArray>
#include <QLatin1StringView>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace hub::update
{

struct Source
{
    QUrl latest;                   ///< GitHub's answer about the newest release.
    QString downloads;             ///< What the address of every file of a release begins with.
    QStringList hosts;             ///< The only ones that a download may lead to. "*." stands for one name and more.
    QByteArray repository;         ///< As GitHub spells it.
    QByteArray repositoryId;       ///< GitHub's number for it: one that somebody makes anew under the same name has another.
    QByteArray workflow;           ///< The only one that makes releases.
    QByteArray environment;        ///< Its signing job runs in this one, and that waits for the owner's approval.
    QList<QByteArray> authorities; ///< Who may sign the certificate of a release, as DER.
    bool isTest = false;
    QLatin1StringView mark;        ///< "TEST UPDATES" in a test build, for --version. No file of a release has these words, see release.yml.

    /** That of the real releases. A test build has another, which only CMake can put in (COMMSHUB_UPDATE_TEST). */
    static const Source& ours();
};

/** "2.1.0": three numbers without needless zeros. Only such a text ever becomes part of an address or the name of a file. */
bool isVersion(const QString& text);
/** False as well when one of the two is no version. */
bool isNewer(const QString& version, const QString& than);

enum class Package { WindowsInstaller, Archive, Deb, Rpm };
QString fileName(Package package, const QString& version); ///< Known without asking anybody. Empty when that is no version.
inline constexpr QLatin1StringView ProofFile("proof.json");
/** The address of a file of the release of this version, or an empty one when that is no version. */
QUrl addressOf(const QString& file, const QString& version, const Source& source = Source::ours());

} // namespace hub::update
