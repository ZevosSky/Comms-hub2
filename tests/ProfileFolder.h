/**
 * @file ProfileFolder.h
 * @brief Where a test with the real engine has its profiles: a folder, or with COMMSHUB_TEST_MOUNT=1 the encrypted one, as in the app.
 */
#pragma once

#include <QDir>
#include <QString>

#ifdef Q_OS_LINUX
#include "vault/VaultMount.h"

#include <cstring>
#endif

/** Has to outlive the engine. */
class ProfileFolder
{
public:
#ifdef Q_OS_LINUX
    explicit ProfileFolder(const QString& folder)
    {
        m_path = folder + QStringLiteral("/profiles");
        if (!isMounted()) { return; }
        hub::MasterKeys keys(1);
        keys[0].id = 1;
        std::memset(keys[0].key.data(), 9, hub::SecretKey::Bytes);
        const hub::VaultMount::Result result = m_mount.start(folder + QStringLiteral("/vault"), keys);
        m_problem = int(result.problem);
        if (m_problem != 0) { qWarning("The encrypted folder can't be shown: %d %s", m_problem, qPrintable(result.detail)); }
        m_path = m_mount.path();
    }
    ~ProfileFolder()
    {
        m_mount.end();
        m_mount.waitForEnd(10000);
        if (isMounted()) { QDir().rmdir(m_path); }          // The helper leaves it there.
    }
    static bool isMounted() { return qEnvironmentVariableIntValue("COMMSHUB_TEST_MOUNT") == 1; }
    /** Whether this system can do what was asked for. */
    static bool isPossible() { return !isMounted() || hub::VaultMount::foreseen().problem == hub::VaultMount::Problem::None; }
    qint64 helper() const { return m_mount.helper(); }
#else
    explicit ProfileFolder(const QString& folder) : m_path(folder + QStringLiteral("/profiles")) {}
    static bool isMounted() { return false; }
    static bool isPossible() { return true; }
#endif

    bool isValid() const { return m_problem == 0; }
    QString path() const { return m_path; }
    QString filePath(const QString& name) const { return m_path + u'/' + name; }

private:
    QString m_path;
    int m_problem = 0;
#ifdef Q_OS_LINUX
    hub::VaultMount m_mount;
#endif
};
