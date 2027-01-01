/**
 * @file UpdateInstallLinux.h
 * @brief The archive replaces its whole folder, and a package is handed to the package manager. See UpdateInstall.h.
 */
#pragma once

#include "app/UpdateInstall.h"
#include "update/Copy.h"

#include <QFile>

namespace hub
{

/**
 * Unpacks the new version beside the folder of the program, tries out whether it starts at all, and marks it. The exchange itself
 * happens in the next start, see update::startWhatCounts().
 */
class ArchiveWay : public UpdateWay
{
public:
    /** `maxUnpacked`: in bytes. Some five times what a version takes. A small file can unpack to more than any disk has. */
    explicit ArchiveWay(update::Copy copy, qint64 maxUnpacked = 2LL * 1024 * 1024 * 1024);

    /** Whether the folder is the user's own, with nothing in it that is not ours, and one that this disk can exchange. */
    static bool isPossible(const update::Copy& copy);

    update::Package package() const override { return update::Package::Archive; }
    qint64 maxBytes() const override { return 500LL * 1024 * 1024; }
    bool refuses(const QString& version) const override;
    bool isOnTrial() const override;
    QString prepared() const override;
    QString open(const QString& version, const QByteArray& proof) override;
    QIODevice* file() override { return &m_file; }
    QString folder() const override;
    int room() const override { return 5; }                 // It unpacks to three and a half times its size.
    QString prepare(const QString& version, const QByteArray& sha256, const std::atomic_bool& stop, bool& isWrong) override;
    void close() override { m_file.close(); }
    void drop() override;
    void tidy() override;

private:
    bool clear() const;
    QString unpack(const QString& version, const QByteArray& sha256, const std::atomic_bool& stop, bool& isWrong);

    update::Copy m_copy;
    qint64 m_maxUnpacked;
    QFile m_file;                                           ///< Has no name, so nobody can open it.
};

/** The .deb and the .rpm. Our program that runs as root checks everything once more, see src/update/root/install-update.cpp. */
class PackageWay : public UpdateWay
{
public:
    /** `helper` and `pkexec`: other programs in tests. */
    PackageWay(update::Package package, QString helper, QString pkexec);

    static bool isPossible(const QString& helper, const QString& pkexec);

    update::Package package() const override { return m_package; }
    qint64 maxBytes() const override { return 500LL * 1024 * 1024; }
    bool isByItself() const override { return false; }
    bool refuses(const QString&) const override { return false; }
    QString prepared() const override { return m_prepared; }
    QString open(const QString& version, const QByteArray& proof) override;
    QIODevice* file() override { return &m_file; }
    QString folder() const override;
    QString prepare(const QString& version, const QByteArray& sha256, const std::atomic_bool& stop, bool& isWrong) override;
    void close() override;
    void drop() override { close(); }
    QString finish(const std::atomic_bool& stop, bool& isCancelled) override;

private:
    update::Package m_package;
    QString m_helper;
    QString m_pkexec;
    QString m_prepared;                                     ///< Written on the thread of prepare(), read when that has ended.
    QFile m_file;                                           ///< Exactly what the helper reads: version, proof, package.
    qint64 m_start = 0;                                     ///< Where the package begins in it.
};

} // namespace hub
