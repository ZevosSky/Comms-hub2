/**
 * @file tst_core_desktop_entry.cpp
 * @brief The command of a Linux desktop entry, taken apart without a shell.
 */
#include "core/DesktopEntry.h"

#include <QTest>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

std::optional<DesktopEntry> read(const QByteArray& lines)
{
    return readDesktopEntry("[Desktop Entry]\nType=Application\nName=WeChat\n" + lines, u"/apps/wechat.desktop"_s);
}

} // namespace

class TestDesktopEntry : public QObject
{
    Q_OBJECT

private slots:
    void commands_data()
    {
        QTest::addColumn<QByteArray>("exec");
        QTest::addColumn<QStringList>("command");
        QTest::newRow("plain") << QByteArray("/usr/bin/wechat") << QStringList { u"/usr/bin/wechat"_s };
        QTest::newRow("place for addresses") << QByteArray("/usr/bin/wechat %U") << QStringList { u"/usr/bin/wechat"_s };
        // As Flatpak writes it, with its marks around the addresses.
        QTest::newRow("flatpak") << QByteArray("/usr/bin/flatpak run --branch=stable --command=wechat --file-forwarding com.tencent.WeChat @@u %U @@")
                                 << QStringList { u"/usr/bin/flatpak"_s, u"run"_s, u"--branch=stable"_s, u"--command=wechat"_s, u"--file-forwarding"_s,
                                                  u"com.tencent.WeChat"_s, u"@@u"_s, u"@@"_s };
        QTest::newRow("quotes") << QByteArray(R"("/opt/We Chat/wechat" "" a"b c"d)") << QStringList { u"/opt/We Chat/wechat"_s, QString(u""_s), u"ab cd"_s };
        // Each backslash stands there twice: once for the file and once for the quotes.
        QTest::newRow("escapes") << QByteArray("run \"a\\\\\"b\" \"\\\\$HOME\" \"c\\\\\\\\d\" e\\sf") << QStringList { u"run"_s, u"a\"b"_s, u"$HOME"_s, uR"(c\d)"_s, u"e"_s, u"f"_s };
        QTest::newRow("codes") << QByteArray("run %% %c --at=%k %i %f%F x%uy") << QStringList { u"run"_s, u"%"_s, u"WeChat"_s, u"--at=/apps/wechat.desktop"_s, u"xy"_s };
        QTest::newRow("no shell") << QByteArray("run a;b $(id) `id` >x | &") << QStringList { u"run"_s, u"a;b"_s, u"$(id)"_s, u"`id`"_s, u">x"_s, u"|"_s, u"&"_s };
        QTest::newRow("spaces") << QByteArray("  run   \t a  ") << QStringList { u"run"_s, u"a"_s };
        // Not in the specification, but the menus of the desktops start them. The first is how a package for Arch Linux is said to do it.
        QTest::newRow("other quotes") << QByteArray("env 'QT_QPA_PLATFORM=wayland;xcb' /usr/bin/wechat %U") << QStringList { u"env"_s, u"QT_QPA_PLATFORM=wayland;xcb"_s, u"/usr/bin/wechat"_s };
        QTest::newRow("a folder in other quotes") << QByteArray("'/opt/We Chat/wechat' '' a'b c'd") << QStringList { u"/opt/We Chat/wechat"_s, QString(u""_s), u"ab cd"_s };
        QTest::newRow("quotes in quotes") << QByteArray(R"(run "it's" 'a"b' 'c\\d')") << QStringList { u"run"_s, u"it's"_s, u"a\"b"_s, uR"(c\d)"_s };
        QTest::newRow("a space without quotes") << QByteArray(R"(/opt/We\\ Chat/wechat a)") << QStringList { u"/opt/We Chat/wechat"_s, u"a"_s };
        QTest::newRow("open other quotes") << QByteArray("run it's") << QStringList();
        QTest::newRow("open quotes") << QByteArray("run \"a b") << QStringList();
        QTest::newRow("unknown code") << QByteArray("run %z") << QStringList();
        QTest::newRow("half a code") << QByteArray("run %") << QStringList();
        QTest::newRow("a line break") << QByteArray(R"(run a\nb)") << QStringList();
        QTest::newRow("a variable first") << QByteArray("A=b run") << QStringList();
        QTest::newRow("nothing") << QByteArray() << QStringList();
        QTest::newRow("only a code") << QByteArray("%U") << QStringList();
    }
    void commands()
    {
        QFETCH(const QByteArray, exec);
        QFETCH(const QStringList, command);
        const std::optional<DesktopEntry> entry = read("Exec=" + exec + '\n');
        QCOMPARE(entry.has_value(), !command.isEmpty());
        if (entry) { QCOMPARE(entry->command, command); }
    }

    void onlyTheRightGroupCounts()
    {
        const std::optional<DesktopEntry> entry = read("# Exec=no\nExec = run \r\nPath=/opt/wechat\nTryExec=run\nExec[de]=no\n\n"
                                                       "[Desktop Action new]\nExec=no\nHidden=true\n[Desktop Entry]\nExec=no\n");
        QVERIFY(entry);
        QCOMPARE(entry->command, QStringList { u"run"_s });
        QCOMPARE(entry->folder, u"/opt/wechat"_s);
        QCOMPARE(entry->tryExec, u"run"_s);
        QVERIFY(!entry->isHidden);
        QVERIFY(!readDesktopEntry("[Desktop Action new]\nType=Application\nExec=run\n", {}));
        QVERIFY(!readDesktopEntry({}, {}));
    }

    void whatIsNoProgramWithAWindow()
    {
        QVERIFY(!read("Exec=run\nTerminal=true\n"));
        QVERIFY(!readDesktopEntry("[Desktop Entry]\nType=Link\nURL=https://example.com/\nExec=run\n", {}));
        const std::optional<DesktopEntry> hidden = read("Exec=run\nHidden=true\n");
        QVERIFY(hidden && hidden->isHidden && hidden->command.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestDesktopEntry)
#include "tst_core_desktop_entry.moc"
