/**
 * @file main.cpp
 * @brief The stress test: the program with its own windows, pressed at random or by a script. See README.md in this folder.
 */
#include "Presses.h"
#include "Run.h"
#include "ScreenSize.h"
#include "World.h"

#include "engine/Engine.h"
#include "ui/ThemeHost.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>

#include <cstdio>
#include <optional>

using namespace Qt::StringLiterals;

namespace
{

// Qt WebEngine is built without run-time type information, and one of its items gets events through here. That is all this
// check has to say about it; the others stay on.
#if defined(__SANITIZE_ADDRESS__) && defined(__GNUC__)
#define STRESS_TAKES_ANY_OBJECT __attribute__((no_sanitize("vptr")))
#else
#define STRESS_TAKES_ANY_OBJECT
#endif

/** Lets the driver see every event on its way. */
class StressApplication : public QApplication
{
public:
    using QApplication::QApplication;
    stress::Presses* watcher = nullptr;

    STRESS_TAKES_ANY_OBJECT bool notify(QObject* receiver, QEvent* event) override
    {
        if (!watcher || (!receiver->isWidgetType() && !receiver->isWindowType())) { return QApplication::notify(receiver, event); }
        return watcher->deliver(receiver, event, [&] { return QApplication::notify(receiver, event); });
    }
};

// The limit fits a release build on a computer that is busy with other things: the longest wait seen there was 123 ms. The
// sanitizers and a debug build are several times slower, and there it is only noted.
#ifdef QT_NO_DEBUG
constexpr int BlockedMs = 250;
#else
constexpr int BlockedMs = 0;
#endif

/** One control, pressed again and again, then a look at everything. At the start and at the end the same things are counted. */
QList<stress::Step> spamScript(const QString& control, int count, int every)
{
    QList<stress::Step> steps { { .number = 1, .action = u"home"_s } };
    if (control.startsWith("strip/"_L1) || control.startsWith("bubble/"_L1))
    {
        steps.append({ .number = 2, .action = u"event"_s });
        steps.last().event = u"tray dock"_s;
        steps.append({ .number = 3, .action = u"rest"_s });
    }
    else
    {
        steps.append({ .number = 2, .action = u"event"_s });
        steps.last().event = u"scroll to"_s;
        steps.last().app = control;
    }
    steps.append({ .number = int(steps.size()) + 1, .action = u"spam"_s, .count = count, .every = every, .hold = every / 3 });
    steps.last().first.control = control;
    steps.append({ .number = int(steps.size()) + 1, .action = u"rest"_s });
    return steps;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc == 3 && qstrcmp(argv[1], "--second-start") == 0) { return stress::runSecondStart(argc, argv, QString::fromLocal8Bit(argv[2])); }

    hub::Engine::prepareProcess(argc, argv);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);    // One of the system could not be closed from here.
    StressApplication app(argc, argv);
    QCoreApplication::setApplicationName(u"Comms Hub Native"_s);
    QGuiApplication::setApplicationDisplayName(u"Comms Hub"_s);
    QApplication::setQuitOnLastWindowClosed(false);
    QApplication::setWindowIcon(QIcon(u":/icon.png"_s));

    QCommandLineParser parser;
    parser.setApplicationDescription(u"Presses everything in Comms Hub at random and says what does not hold."_s);
    parser.addHelpOption();
    const QCommandLineOption folder(u"folder"_s, u"For the trace, the pictures and the program's data. Is made."_s, u"path"_s);
    const QCommandLineOption seed(u"seed"_s, u"Which run."_s, u"number"_s, u"1"_s);
    const QCommandLineOption steps(u"steps"_s, u"How many steps."_s, u"number"_s, u"200"_s);
    const QCommandLineOption seconds(u"seconds"_s, u"Ends after this time, whichever comes first."_s, u"number"_s, u"0"_s);
    const QCommandLineOption pages(u"pages"_s, u"\"fake\": widgets. \"web\": real pages in the engine of this build."_s, u"kind"_s, u"fake"_s);
    const QCommandLineOption input(u"input"_s, u"\"qt\": straight into the program. \"system\": the mouse and the keyboard of the system."_s, u"way"_s, u"qt"_s);
    const QCommandLineOption ownScreen(u"own-screen"_s, u"Nobody else uses this screen: its resolution may be changed."_s);
    const QCommandLineOption blocked(u"blocked"_s, u"The longest time in milliseconds without an answer. 0: no limit."_s, u"ms"_s, QString::number(BlockedMs));
    const QCommandLineOption hang(u"hang"_s, u"After so many milliseconds without an answer the run is ended."_s, u"ms"_s, u"20000"_s);
    const QCommandLineOption pictures(u"pictures"_s, u"One every so many steps. 0: only of what is wrong."_s, u"steps"_s, u"25"_s);
    const QCommandLineOption theme(u"theme"_s, u"Instead of the seed's."_s, u"id"_s);
    const QCommandLineOption replay(u"replay"_s, u"The steps of this trace, and the seed's settings."_s, u"trace"_s);
    const QCommandLineOption spam(u"spam"_s, u"Only this: one control pressed again and again, or \"all\", one after the other."_s, u"control"_s);
    const QCommandLineOption count(u"count"_s, u"How often, with --spam."_s, u"number"_s, u"200"_s);
    const QCommandLineOption every(u"every"_s, u"Milliseconds from one press to the next, with --spam."_s, u"ms"_s, u"30"_s);
    const QCommandLineOption encrypt(u"encrypt"_s, u"With encrypted sign-ins, which the program may turn off and on again. Only on Linux, and with \"--pages web\"."_s);
    parser.addOptions({ folder, seed, steps, seconds, pages, input, ownScreen, blocked, hang, pictures, theme, replay, spam, count, every, encrypt });
    parser.process(app);

    stress::RunOptions options;
    options.folder = parser.value(folder);
    options.seed = parser.value(seed).toULongLong();
    options.steps = parser.value(steps).toInt();
    options.seconds = parser.value(seconds).toInt();
    options.web = parser.value(pages) == "web"_L1;
    options.system = parser.value(input) == "system"_L1;
    options.ownScreen = parser.isSet(ownScreen) || QGuiApplication::platformName() == "offscreen"_L1;
    options.blockedMs = parser.value(blocked).toInt();
    options.hangMs = parser.value(hang).toInt();
    options.pictureEvery = parser.value(pictures).toInt();
    options.theme = parser.value(theme);
    options.isEncrypted = parser.isSet(encrypt);
    if (options.folder.isEmpty())
    {
        std::fprintf(stderr, "--folder is missing\n");
        return 2;
    }
#ifndef Q_OS_LINUX
    options.web = options.web && !options.isEncrypted;
#endif
    if (options.isEncrypted && !options.web)
    {
        std::fprintf(stderr, "--encrypt is there only on Linux, and with \"--pages web\"\n");
        return 2;
    }
    QString problem;
    if (parser.isSet(replay))
    {
        const std::optional<stress::TraceFile> trace = stress::TraceFile::read(parser.value(replay), &problem);
        if (!trace || trace->steps.isEmpty())
        {
            std::fprintf(stderr, "%s\n", problem.isEmpty() ? "The trace has no steps" : qPrintable(problem));
            return 2;
        }
        options.script = trace->steps;
        options.script.removeIf([](const stress::Step& one) { return one.action == "quit"_L1; }); // It comes by itself.
        options.seed = trace->head.value("seed"_L1).toString().toULongLong();
        options.theme = trace->head.value("theme"_L1).toString();
        options.dark = trace->head.value("dark"_L1).toBool();
        options.update = trace->head.value("update"_L1).toBool();
    }
    else if (parser.value(spam) == "all"_L1)
    {
        options.tour = true;
        options.count = parser.value(count).toInt();
        options.every = parser.value(every).toInt();
    }
    else if (parser.isSet(spam)) { options.script = spamScript(parser.value(spam), parser.value(count).toInt(), parser.value(every).toInt()); }

    // Without a desktop Qt has a small square one, on which the program is always a narrow window.
    if (QGuiApplication::platformName() == "offscreen"_L1)
    {
        stress::startWithScreenSize(QSize(1920, 1080));
        QCoreApplication::processEvents();
    }
    double textScale = 1.0;
    const hub::ThemeHost look([&textScale] { return textScale; });
    stress::Run run(options, &textScale);
    if (!run.prepare(&problem))
    {
        std::fprintf(stderr, "%s\n", qPrintable(problem));
        return 2;
    }
    app.watcher = &run.presses();
    const int complaints = run.exec();
    app.watcher = nullptr;
    return complaints == 0 ? 0 : 1;
}
