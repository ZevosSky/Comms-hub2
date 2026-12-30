/**
 * @file tst_ui_other_program.cpp
 * @brief Another program is found where the system has it written down, and started. No real one is needed: what stands in for it is
 *        this very test, started once more, and what stands in for the system's registration is a folder or a key of our own.
 */
#include "platform/OtherProgram.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <memory>

#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

constexpr const char* PartVariable = "COMMSHUB_TEST_OTHER_PROGRAM"; ///< Set: this is not the test but the other program. Its folder for notes.

/** One that runs once and no more: the first stays until it is told to end, and every later one only asks it to show its window. */
int otherProgram(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QDir notes(qEnvironmentVariable(PartVariable));
    QLockFile lock(notes.filePath(u"running"_s));
    lock.setStaleLockTime(0);
    const bool isFirst = lock.tryLock(0);
    QJsonArray files;
#ifdef Q_OS_LINUX
    for (const QFileInfo& one : QDir(u"/proc/self/fd"_s).entryInfoList(QDir::Files | QDir::System)) { files.append(one.symLinkTarget()); }
#endif
    const QJsonObject note { { u"what"_s, isFirst ? u"started"_s : u"shown"_s }, { u"arguments"_s, QJsonArray::fromStringList(app.arguments().sliced(1)) },
                             { u"folder"_s, QDir::currentPath() }, { u"files"_s, files },
                             { u"token"_s, qEnvironmentVariable("XDG_ACTIVATION_TOKEN") }, { u"older token"_s, qEnvironmentVariable("DESKTOP_STARTUP_ID") } };
    QFile file(notes.filePath(u"note-%1.new"_s.arg(app.applicationPid())));
    if (!file.open(QIODevice::WriteOnly)) { return 1; }
    file.write(QJsonDocument(note).toJson());
    file.close();
    file.rename(notes.filePath(u"note-%1.json"_s.arg(app.applicationPid())));
    QElapsedTimer clock;
    for (clock.start(); isFirst && clock.elapsed() < 30'000 && !notes.exists(u"end"_s);) { QThread::msleep(20); }
    return 0;
}

/** The folder of an installation, and what it has written down. */
class Installed
{
public:
    Installed()
    {
        notes.mkpath(notes.path());
        program.mkpath(program.path());
#ifdef Q_OS_WIN
        file = program.filePath(u"Weixin.exe"_s);
        QFile::copy(QCoreApplication::applicationFilePath(), file);
#else
        file = program.filePath(u"wechat"_s);
        QFile::link(QCoreApplication::applicationFilePath(), file);
#endif
        qputenv(PartVariable, notes.path().toLocal8Bit());
    }
    ~Installed()
    {
        qunsetenv(PartVariable);
        QFile end(notes.filePath(u"end"_s));
        if (end.open(QIODevice::WriteOnly)) { end.close(); }
        QLockFile lock(notes.filePath(u"running"_s));
        lock.setStaleLockTime(0);
        lock.tryLock(5000);
    }

    /** What the next start leaves behind. Empty: nothing within some seconds. */
    QJsonObject nextNote() const
    {
        QStringList found;
        if (!QTest::qWaitFor([&] { return !(found = notes.entryList({ u"note-*.json"_s })).isEmpty(); }, 15'000)) { return {}; }
        QFile note(notes.filePath(found.constFirst()));
        if (!note.open(QIODevice::ReadOnly)) { return {}; }
        const QJsonObject result = QJsonDocument::fromJson(note.readAll()).object();
        note.close();
        note.remove();
        return result;
    }

    QTemporaryDir folder;
    QDir notes { folder.filePath(u"notes"_s) };
    QDir program { folder.filePath(u"Programs/We Chat"_s) };
    QString file;
};

const programs::Program& weChat() { return *programs::byKey(u"wechat"); }

#ifdef Q_OS_LINUX
/** Which of several it is, told by its arguments. */
QString whichOf(const std::optional<FoundProgram>& found) { return found ? found->arguments.join(u' ') : u"none"_s; }

bool writeEntry(const QString& folder, const QByteArray& lines, const QString& name = u"wechat.desktop"_s)
{
    QDir().mkpath(folder);
    QFile file(folder + u'/' + name);
    return file.open(QIODevice::WriteOnly) && file.write("[Desktop Entry]\nType=Application\nName=WeChat\n" + lines) > 0;
}
#elif defined(Q_OS_WIN)
/** Which of several it is, told by its file. */
QString whichOf(const std::optional<FoundProgram>& found) { return found ? QFileInfo(found->file).fileName() : u"none"_s; }

/** What the program reads as the part of the registry that is for all users lies in a key of this user, while this lives. */
class Registry
{
public:
    Registry()
    {
        RegDeleteTreeW(HKEY_CURRENT_USER, Path);
        RegCreateKeyExW(HKEY_CURRENT_USER, Path, 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &m_key, nullptr);
        RegOverridePredefKey(HKEY_LOCAL_MACHINE, m_key);
    }
    ~Registry()
    {
        RegOverridePredefKey(HKEY_LOCAL_MACHINE, nullptr);
        RegCloseKey(m_key);
        RegDeleteTreeW(HKEY_CURRENT_USER, Path);
    }
    void write(const QString& entry, const wchar_t* name, const QString& value) const
    {
        const std::wstring path = (uR"(SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\)"_s + entry).toStdWString();
        const std::wstring text = QDir::toNativeSeparators(value).toStdWString();
        HKEY key = nullptr;
        RegCreateKeyExW(m_key, path.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_SET_VALUE, nullptr, &key, nullptr);
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(text.c_str()), DWORD((text.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
    }

private:
    static constexpr const wchar_t* Path = L"Software\\CommsHubTestOtherProgram";
    HKEY m_key = nullptr;
};
#endif

} // namespace

class TestOtherProgram : public QObject
{
    Q_OBJECT

private slots:
    /** The first start opens it. While it runs, the next one is how it is asked to come to the front. */
    void startsItAndAsksItAgain()
    {
        const Installed installed;
#ifdef Q_OS_LINUX
        const QString entries = installed.folder.filePath(u"applications"_s);
        QVERIFY(!findProgramIn({ entries }, weChat()));
        QVERIFY(writeEntry(entries, "Exec=\"" + installed.file.toLocal8Bit() + "\" --from \"the menu\" %U\nPath=" + installed.program.path().toLocal8Bit() + '\n'));
        const std::optional<FoundProgram> found = findProgramIn({ entries }, weChat());
        const QStringList arguments { u"--from"_s, u"the menu"_s };
#else
        const Registry registry;
        QVERIFY(!findProgram(weChat()));
        registry.write(u"Weixin"_s, L"InstallLocation", installed.program.path());
        const std::optional<FoundProgram> found = findProgram(weChat());
        const QStringList arguments;
#endif
        QVERIFY(found);
        QCOMPARE(QDir::fromNativeSeparators(found->file), installed.file);
        QCOMPARE(found->arguments, arguments);

        QVERIFY(startProgram(*found, {}));
        const QJsonObject first = installed.nextNote();
        QCOMPARE(first["what"_L1].toString(), u"started"_s);
        QCOMPARE(first["arguments"_L1].toArray(), QJsonArray::fromStringList(arguments));
        QCOMPARE(QDir(first["folder"_L1].toString()).canonicalPath(), installed.program.canonicalPath()); // Its own, not ours.

        QVERIFY(startProgram(*found, {}));
        QCOMPARE(installed.nextNote()["what"_L1].toString(), u"shown"_s);
    }

    void whatIsGoneDoesNotStart()
    {
        const QTemporaryDir folder;
        QVERIFY(!startProgram({ folder.filePath(u"gone"_s), {}, folder.path() }, {}));
    }

    /** Only a Wayland desktop has something to answer here. All others let a program that somebody has just clicked in do it. */
    void elsewhereNobodyHasToBeAsked()
    {
        if (QGuiApplication::platformName().startsWith("wayland"_L1)) { QSKIP("tst_ui_layershell has a desktop of its own for that"); }
        QStringList answers;
        askLeave(this, nullptr, [&](const QString& leave) { answers.append(leave); });
        QCOMPARE(answers, QStringList { QString() });
    }

#ifdef Q_OS_LINUX
    void whichEntryCounts()
    {
        const Installed installed;
        const QString mine = installed.folder.filePath(u"mine"_s);
        const QString all = installed.folder.filePath(u"all"_s);
        const QString flatpak = installed.folder.filePath(u"flatpak"_s);
        const QByteArray start = "Exec=\"" + installed.file.toLocal8Bit() + '"';
        const auto found = [&] { return findProgramIn({ mine, all, flatpak }, weChat()); };
        QVERIFY(!found());

        QVERIFY(writeEntry(flatpak, start + " flatpak\n", u"com.tencent.WeChat.desktop"_s));
        QCOMPARE(whichOf(found()), u"flatpak"_s);
        QCOMPARE(found()->folder, QDir::homePath());        // It says nothing about that, and ours it must not be.
        QVERIFY(writeEntry(all, start + " package\nPath=/no/such/folder\n"));
        QCOMPARE(whichOf(found()), u"package"_s);
        QCOMPARE(found()->folder, QDir::homePath());

        // What the user has changed for himself stands before the one for all, also when it says that there is none.
        QVERIFY(writeEntry(mine, start + " mine\n"));
        QCOMPARE(whichOf(found()), u"mine"_s);
        QVERIFY(writeEntry(mine, start + " mine\nHidden=true\n"));
        QCOMPARE(whichOf(found()), u"flatpak"_s);
        QVERIFY(QFile::remove(flatpak + u"/com.tencent.WeChat.desktop"_s));
        QVERIFY(!found());
        QVERIFY(QFile::remove(mine + u"/wechat.desktop"_s));
        QVERIFY(found());

        // A package that was removed can leave its entry behind.
        QVERIFY(writeEntry(all, start + "\nTryExec=/no/such/program\n"));
        QVERIFY(!found());
        QVERIFY(writeEntry(all, "Exec=/no/such/program\n"));
        QVERIFY(!found());
        QVERIFY(writeEntry(all, "Exec=./wechat\n"));
        QVERIFY(!found());
        QVERIFY(writeEntry(all, "Exec=sh\n"));              // A name alone is looked for as the desktop does it.
        QVERIFY(found());
        QVERIFY(found()->file.endsWith("/sh"_L1));
    }

    void whereItLooks()
    {
        const Installed installed;
        const auto restore = qScopeGuard([before = qgetenv("XDG_DATA_HOME"), had = qEnvironmentVariableIsSet("XDG_DATA_HOME")]
        {
            if (had) { qputenv("XDG_DATA_HOME", before); }
            else { qunsetenv("XDG_DATA_HOME"); }
        });
        qputenv("XDG_DATA_HOME", installed.folder.path().toLocal8Bit());
        const QByteArray start = "Exec=\"" + installed.file.toLocal8Bit() + '"';
        // Flatpak's folder for one user, of which a desktop that began earlier has not heard.
        QVERIFY(writeEntry(installed.folder.filePath(u"flatpak/exports/share/applications"_s), start + " flatpak\n", u"com.tencent.WeChat.desktop"_s));
        if (!findProgramIn({ u"/usr/share/applications"_s, u"/usr/local/share/applications"_s }, weChat())) { QCOMPARE(whichOf(findProgram(weChat())), u"flatpak"_s); }
        QVERIFY(writeEntry(installed.folder.filePath(u"applications"_s), start + " package\n"));
        QCOMPARE(whichOf(findProgram(weChat())), u"package"_s);
    }

    /** With the desktop's leave it comes to the front. The one that we were started with is not for it. */
    void theLeaveGoesAlong()
    {
        const Installed installed;
        const FoundProgram program { installed.file, {}, installed.program.path() };
        const auto clean = qScopeGuard([] { qunsetenv("XDG_ACTIVATION_TOKEN"); qunsetenv("DESKTOP_STARTUP_ID"); });
        qputenv("XDG_ACTIVATION_TOKEN", "ours");
        qputenv("DESKTOP_STARTUP_ID", "ours");
        QVERIFY(startProgram(program, u"leave-1"_s));
        const QJsonObject with = installed.nextNote();
        QCOMPARE(with["token"_L1].toString(), u"leave-1"_s);
        QCOMPARE(with["older token"_L1].toString(), u"leave-1"_s);
        QVERIFY(startProgram(program, {}));
        const QJsonObject without = installed.nextNote();
        QCOMPARE(without["token"_L1].toString(), QString());
        QCOMPARE(without["older token"_L1].toString(), QString());
        QCOMPARE(qgetenv("XDG_ACTIVATION_TOKEN"), QByteArray("ours"));
    }

    /** The engine has the files of the profiles open in a way that lets every program we start have them. */
    void itGetsNoneOfOurFiles()
    {
        const Installed installed;
        const QString path = installed.folder.filePath(u"secret"_s);
        const int secret = ::open(path.toLocal8Bit().constData(), O_RDWR | O_CREAT, 0600);
        QVERIFY(secret > STDERR_FILENO);
        const auto close = qScopeGuard([secret] { ::close(secret); });
        QVERIFY(startProgram({ installed.file, {}, installed.program.path() }, {}));
        const QJsonArray files = installed.nextNote()["files"_L1].toArray();
        QVERIFY(files.contains(QJsonValue(u"/dev/null"_s))); // The list is one.
        QVERIFY(!files.contains(QJsonValue(path)));
    }
#elif defined(Q_OS_WIN)
    void whichEntryCounts()
    {
        const Installed installed;
        const Registry registry;
        registry.write(u"Other"_s, L"InstallLocation", installed.program.path());
        QVERIFY(!findProgram(weChat()));
        registry.write(u"Weixin"_s, L"InstallLocation", installed.folder.path()); // Written down, but not there.
        QVERIFY(!findProgram(weChat()));
        registry.write(u"Weixin"_s, L"InstallLocation", QString());
        registry.write(u"Weixin"_s, L"UninstallString", u'"' + installed.program.filePath(u"Uninstall.exe"_s) + u'"');
        QVERIFY(findProgram(weChat()));

        // The older one has another name. The newer one is taken where both are.
        QVERIFY(QFile::copy(installed.file, installed.program.filePath(u"WeChat.exe"_s)));
        registry.write(u"WeChat"_s, L"InstallLocation", installed.program.path());
        QCOMPARE(whichOf(findProgram(weChat())), u"Weixin.exe"_s);
        registry.write(u"Weixin"_s, L"UninstallString", QString());
        QCOMPARE(whichOf(findProgram(weChat())), u"WeChat.exe"_s);
    }

    /** What some library has opened for the programs that it starts itself is not for this one. Nobody could delete the file while that runs. */
    void itGetsNoneOfOurFiles()
    {
        const Installed installed;
        const QString path = QDir::toNativeSeparators(installed.folder.filePath(u"secret"_s));
        SECURITY_ATTRIBUTES forAll { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
        const HANDLE secret = CreateFileW(path.toStdWString().c_str(), GENERIC_WRITE, 0, &forAll, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        QVERIFY(secret != INVALID_HANDLE_VALUE);
        const bool isStarted = startProgram({ installed.file, {}, installed.program.path() }, {});
        CloseHandle(secret);
        QVERIFY(isStarted);
        QCOMPARE(installed.nextNote()["what"_L1].toString(), u"started"_s); // And it stays until the end of this test.
        QVERIFY(QFile::remove(path));
    }
#endif
};

int main(int argc, char** argv)
{
    if (qEnvironmentVariableIsSet(PartVariable)) { return otherProgram(argc, argv); }
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) { qputenv("QT_QPA_PLATFORM", "offscreen"); }
    QGuiApplication app(argc, argv);
    TestOtherProgram test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_ui_other_program.moc"
