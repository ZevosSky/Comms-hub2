/**
 * @file tst_app_update.cpp
 * @brief Fetching, waiting and preparing an update, against a small server on 127.0.0.1 that also does everything wrong.
 *
 * What a proof is worth has a test of its own (tst_update_proof.cpp). Here one is only a yes or a no.
 */
#include "Helper.h"
#include "app/SpareSignIns.h"
#include "app/Updater.h"
#include "core/Version.h"

#ifndef Q_OS_WIN
#include "app/UpdateInstallLinux.h"
#endif

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#ifndef Q_OS_WIN
#include <csignal>
#include <unistd.h>
#endif

using namespace hub;
using namespace Qt::StringLiterals;
using Status = UpdateInfo::Status;

namespace
{

/** With a folder and a file: unpacks that archive beside that version, instead of running the tests. */
const QString UnpackSwitch = u"--unpack"_s;

QByteArray sha256(const QByteArray& data) { return QCryptographicHash::hash(data, QCryptographicHash::Sha256); }

/** http on 127.0.0.1, which only a source for tests may use. */
class Server : public QTcpServer
{
public:
    struct Answer
    {
        int status = 200;
        QByteArray body = {};
        QByteArray headers = {};
        enum class Fault { None, Silent, CutOff, Endless } fault = Fault::None;
    };

    Server()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this]()
        {
            while (QTcpSocket* socket = nextPendingConnection())
            {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket]() { read(*socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    QString address() const { return u"http://127.0.0.1:%1"_s.arg(serverPort()); }
    QUrl url(const QString& path) const { return QUrl(address() + path); }

    QHash<QString, Answer> answers;
    QStringList requests;
    QByteArray lastRequest;

private:
    void read(QTcpSocket& socket)
    {
        const QByteArray request = socket.property("request").toByteArray() + socket.readAll();
        socket.setProperty("request", request);
        if (!request.contains("\r\n\r\n")) { return; }
        socket.setProperty("request", {});
        lastRequest = request;
        const QString path = QString::fromLatin1(request.split(' ').value(1));
        requests.append(path);
        const Answer answer = answers.value(path, Answer { .status = 404, .body = "no" });
        QByteArray head = "HTTP/1.1 " + QByteArray::number(answer.status) + " x\r\nConnection: close\r\n" + answer.headers;
        if (answer.fault != Answer::Fault::Endless) { head += "Content-Length: " + QByteArray::number(answer.body.size()) + "\r\n"; }
        socket.write(head + "\r\n");
        switch (answer.fault)
        {
        case Answer::Fault::None: socket.write(answer.body); break;
        case Answer::Fault::CutOff: socket.write(answer.body.first(answer.body.size() / 2)); break;
        case Answer::Fault::Silent: socket.write(answer.body.first(1)); return;
        case Answer::Fault::Endless:
            connect(&socket, &QTcpSocket::bytesWritten, &socket, [&socket]()
            {
                if (socket.bytesToWrite() < 1024 * 1024) { socket.write(QByteArray(256 * 1024, 'x')); }
            });
            socket.write(QByteArray(256 * 1024, 'x'));
            return;
        }
        socket.disconnectFromHost();
    }
};

update::Source sourceOf(const Server& server)
{
    update::Source source;
    source.latest = server.url(u"/latest"_s);
    source.downloads = server.address() + u"/download/"_s;
    source.hosts = { u"127.0.0.1"_s };
    source.isTest = true;
    return source;
}

/** Remembers what it is asked, and prepares nothing. */
class FakeWay : public UpdateWay
{
public:
    struct Log
    {
        QStringList calls;
        QByteArray written;
        QByteArray proof;
        QString prepared;
        QString refused;
        QString openProblem;
        QString prepareProblem;
        QString finishProblem;
        QString folder;
        int room = 3;
        bool cancels = false;
        bool byItself = true;
        bool isOnTrial = false;
        std::atomic_bool waits = false;                     ///< prepare() goes on until it is told to stop.
        std::atomic_bool isStopped = false;
    };
    explicit FakeWay(std::shared_ptr<Log> log) : m_log(std::move(log)) {}

    update::Package package() const override { return m_log->byItself ? update::Package::Archive : update::Package::Deb; }
    qint64 maxBytes() const override { return 1024 * 1024; }
    bool isByItself() const override { return m_log->byItself; }
    bool refuses(const QString& version) const override { return version == m_log->refused; }
    bool isOnTrial() const override { return m_log->isOnTrial; }
    QString prepared() const override { return m_log->prepared; }
    QString open(const QString& version, const QByteArray& proof) override
    {
        m_log->calls.append(u"open "_s + version);
        m_log->proof = proof;
        m_buffer.setData({});
        return m_buffer.open(QIODevice::ReadWrite) ? m_log->openProblem : u"no"_s;
    }
    QIODevice* file() override { return &m_buffer; }
    QString folder() const override { return m_log->folder; }
    int room() const override { return m_log->room; }
    QString prepare(const QString& version, const QByteArray& sha, const std::atomic_bool& stop, bool& isWrong) override
    {
        while (m_log->waits && !stop) { QThread::msleep(5); }
        if (stop) { m_log->isStopped = true; return u"stopped"_s; }
        m_log->written = m_buffer.data();
        isWrong = sha256(m_buffer.data()) != sha;
        if (isWrong) { return u"wrong"_s; }
        if (m_log->prepareProblem.isEmpty()) { m_log->prepared = version; }
        return m_log->prepareProblem;
    }
    void close() override { m_buffer.close(); }
    void drop() override { m_log->calls.append(u"drop"_s); m_log->prepared.clear(); }
    QString finish(const std::atomic_bool&, bool& isCancelled) override
    {
        m_log->calls.append(u"finish"_s);
        isCancelled = m_log->cancels;
        return m_log->finishProblem;
    }

private:
    std::shared_ptr<Log> m_log;
    QBuffer m_buffer;
};

/** A server with a release, and an Updater that asks it. */
struct Bench
{
    Server server;
    std::shared_ptr<FakeWay::Log> log = std::make_shared<FakeWay::Log>();
    QString version = u"9.1.0"_s;
    QByteArray file = "the new version";
    QJsonObject release;
    QDateTime now = QDateTime::currentDateTimeUtc();
    update::Proof proof;
    bool isQuiet = true;
    UpdateTroubles troubles;                                ///< As the settings keep them from one start to the next.
    std::unique_ptr<Updater> updater;

    Bench()
    {
        proof.doubt = update::Doubt::None;
        proof.signedAt = now.addDays(-3);
        publish(version, now.addDays(-2));
    }

    void publish(const QString& number, const QDateTime& at)
    {
        version = number;
        release = { { u"tag_name"_s, u"v"_s + number }, { u"html_url"_s, u"https://github.com/ZevosSky/Comms-hub2/releases/tag/v"_s + number },
                    { u"published_at"_s, at.toString(Qt::ISODate) },
                    // Must not be used: what the answer says about addresses.
                    { u"assets"_s, QJsonArray { QJsonObject { { u"name"_s, u"proof.json"_s }, { u"browser_download_url"_s, server.address() + u"/elsewhere"_s } } } } };
        const QString folder = u"/download/v%1/"_s.arg(number);
        for (const bool isDeb : { false, true })
        {
            const QString name = update::fileName(isDeb ? update::Package::Deb : update::Package::Archive, number);
            proof.files[name] = sha256(file);
            server.answers[folder + name] = { .body = file };
        }
        server.answers[folder + u"proof.json"_s] = { .body = "the proof of " + number.toLatin1() };
        answerLatest();
    }

    void answerLatest()
    {
        const QString date = QLocale::c().toString(now, u"ddd, dd MMM yyyy hh:mm:ss 'GMT'"_s);
        server.answers[u"/latest"_s] = { .body = QJsonDocument(release).toJson(), .headers = "Date: " + date.toLatin1() + "\r\n" };
    }

    void start(bool byItself = true)
    {
        Updater::Parts parts;
        parts.source = sourceOf(server);
        parts.way = std::make_unique<FakeWay>(log);
        parts.readProof = [this](const QByteArray& bundle, const QString& wanted)
        {
            return bundle == "the proof of " + wanted.toLatin1() ? proof : update::Proof();
        };
        parts.mayFetch = [this](const std::function<void()>& then) { if (isQuiet) { then(); } };
        parts.trialPauseMs = 20;
        updater = std::make_unique<Updater>(std::move(parts));
        updater->setTroubles(troubles);
        QObject::connect(updater.get(), &Updater::troubled, updater.get(), [this](const UpdateTroubles& found) { troubles = found; });
        updater->setByItself(byItself);
    }

    Status status() const { return updater->info().status; }
    qsizetype fetched() const { return server.requests.filter(u"/download/"_s).size(); }

    /** Checks, and waits until nothing goes on any more. */
    Status check()
    {
        QSignalSpy changes(updater.get(), &Updater::changed);
        updater->check();
        return settle(changes);
    }
    Status settle(QSignalSpy& changes)
    {
        const auto isBusy = [this]() { return status() == Status::Checking || status() == Status::Fetching || status() == Status::Installing; };
        qsizetype seen = -1;
        while (isBusy() || changes.size() != seen)
        {
            seen = changes.size();
            if (!changes.wait(isBusy() ? 10000 : 150) && isBusy()) { break; }
        }
        return status();
    }
    Status install()
    {
        QSignalSpy changes(updater.get(), &Updater::changed);
        updater->install();
        return settle(changes);
    }
};

} // namespace

class TestAppUpdate : public QObject
{
    Q_OBJECT

private slots:
    // -------------------------------------------------------------------------------------------------- fetching

    void leadsOnlyToGitHub_data()
    {
        QTest::addColumn<QString>("address");
        QTest::addColumn<bool>("isGood");
        const auto row = [](const char* address, bool isGood) { QTest::newRow(address) << QString::fromLatin1(address) << isGood; };
        row("https://github.com/x", true);
        row("https://release-assets.githubusercontent.com/x?y=z", true);
        row("https://a.b.githubusercontent.com/x", true);
        row("http://github.com/x", false);
        row("https://githubusercontent.com/x", false);
        row("https://evilgithubusercontent.com/x", false);
        row("https://.githubusercontent.com/x", false);
        row("https://github.com.evil.example/x", false);
        row("https://www.github.com/x", false);
        row("https://github.com:444/x", false);
        row("https://me@github.com/x", false);
        row("https://me:x@github.com/x", false);
        row("https://github.com@evil.example/x", false);
        row("file:///etc/passwd", false);
        row("ftp://github.com/x", false);
        row("http://127.0.0.1:80/x", false);
        row("https://127.0.0.1/x", false);
        row("", false);
    }

    void leadsOnlyToGitHub()
    {
        QFETCH(const QString, address);
        QFETCH(const bool, isGood);
        update::Source source = update::Source::ours();
        QCOMPARE(source.hosts, (QStringList { u"github.com"_s, u"*.githubusercontent.com"_s }));
        QVERIFY(!source.isTest);
        QCOMPARE(isDownloadAddress(QUrl(address), source), isGood);
    }

    void fetches_data()
    {
        using Fault = Server::Answer::Fault;
        QTest::addColumn<Server::Answer>("answer");
        QTest::addColumn<UpdateFetch::End>("end");
        const QByteArray body(300 * 1024, 'a');
        QTest::newRow("a file") << Server::Answer { .body = body } << UpdateFetch::End::Done;
        QTest::newRow("sent on") << Server::Answer { .status = 302, .headers = "Location: /good\r\n" } << UpdateFetch::End::Done;
        const Server::Answer another { .status = 302, .headers = "Location: http://localhost:%PORT%/good\r\n" };
        QTest::newRow("sent to another host") << another << UpdateFetch::End::Refused;
        const Server::Answer elsewhere { .status = 302, .headers = "Location: https://evil.example/good\r\n" };
        QTest::newRow("sent to https elsewhere") << elsewhere << UpdateFetch::End::Refused;
        QTest::newRow("sent in a circle") << Server::Answer { .status = 302, .headers = "Location: /file\r\n" } << UpdateFetch::End::Unreachable;
        QTest::newRow("too large") << Server::Answer { .body = QByteArray(2 * 1024 * 1024, 'a') } << UpdateFetch::End::Refused;
        QTest::newRow("without an end") << Server::Answer { .fault = Fault::Endless } << UpdateFetch::End::Refused;
        QTest::newRow("silent") << Server::Answer { .body = body, .fault = Fault::Silent } << UpdateFetch::End::Unreachable;
        QTest::newRow("cut off") << Server::Answer { .body = body, .fault = Fault::CutOff } << UpdateFetch::End::Unreachable;
        QTest::newRow("missing") << Server::Answer { .status = 404, .body = body } << UpdateFetch::End::Missing;
        QTest::newRow("out of order") << Server::Answer { .status = 500, .body = body } << UpdateFetch::End::Unreachable;
        QTest::newRow("only a part") << Server::Answer { .status = 206, .body = body } << UpdateFetch::End::Unreachable;
    }

    void fetches()
    {
        QFETCH(Server::Answer, answer);
        QFETCH(const UpdateFetch::End, end);
        Server server;
        answer.headers.replace("%PORT%", QByteArray::number(server.serverPort()));
        server.answers[u"/file"_s] = answer;
        server.answers[u"/good"_s] = { .body = "good" };
        QBuffer into;
        QVERIFY(into.open(QIODevice::WriteOnly));
        UpdateFetch fetch(nullptr, { .silenceMs = 1000, .totalMs = 20000 });
        QSignalSpy finished(&fetch, &UpdateFetch::finished);
        fetch.start(server.url(u"/file"_s), 1024 * 1024, into, sourceOf(server));
        QVERIFY(finished.wait(15000));
        QCOMPARE(finished.first().first().value<UpdateFetch::End>(), end);
        QVERIFY(into.size() <= 1024 * 1024);
        if (end == UpdateFetch::End::Done) { QCOMPARE(into.data(), answer.status == 200 ? answer.body : QByteArray("good")); }
        QVERIFY(server.lastRequest.contains("Accept-Encoding: identity"));
        QVERIFY(!fetch.isRunning());
        QTest::qWait(50);
        QCOMPARE(finished.size(), 1);
    }

    void readsTheLength()
    {
        QCOMPARE(announcedLength("300"), 300);
        QCOMPARE(announcedLength("0, 300"), 300);           // Sent on, asked again, and then the file.
        for (const char* none : { "", "0, ", "many", "-3" }) { QCOMPARE(announcedLength(none), -1); }
    }

    void fetchingHasAnEnd()
    {
        Server server;
        server.answers[u"/file"_s] = { .fault = Server::Answer::Fault::Endless };
        QFile nothing(u"/dev/null"_s);
        if (!nothing.open(QIODevice::WriteOnly)) { QSKIP("There is no /dev/null here"); }
        UpdateFetch fetch(nullptr, { .silenceMs = 5000, .totalMs = 300 });
        QSignalSpy finished(&fetch, &UpdateFetch::finished);
        fetch.start(server.url(u"/file"_s), std::numeric_limits<qint64>::max(), nothing, sourceOf(server));
        QVERIFY(finished.wait(3000));
        QCOMPARE(finished.first().first().value<UpdateFetch::End>(), UpdateFetch::End::Unreachable);
    }

    void aFullDisk()
    {
        Server server;
        server.answers[u"/file"_s] = { .body = QByteArray(300 * 1024, 'a') };
        QFile full(u"/dev/full"_s);
        if (!full.open(QIODevice::WriteOnly | QIODevice::Unbuffered)) { QSKIP("There is no /dev/full here"); }
        UpdateFetch fetch;
        QSignalSpy finished(&fetch, &UpdateFetch::finished);
        fetch.start(server.url(u"/file"_s), 1024 * 1024, full, sourceOf(server));
        QVERIFY(finished.wait());
        QCOMPARE(finished.first().first().value<UpdateFetch::End>(), UpdateFetch::End::NoRoom);
    }

    // -------------------------------------------------------------------------------------------- when, and what of it

    void installsByItself()
    {
        Bench bench;
        bench.start();
        QCOMPARE(bench.check(), Status::Ready);
        QCOMPARE(bench.updater->ready(), u"9.1.0"_s);
        QCOMPARE(bench.log->written, bench.file);
        QCOMPARE(bench.log->calls, QStringList { u"open 9.1.0"_s });
        // Nothing but the three known addresses, whatever the answer says.
        QCOMPARE(bench.server.requests, (QStringList { u"/latest"_s, u"/download/v9.1.0/proof.json"_s,
                                                       u"/download/v9.1.0/comms-hub-native-9.1.0-linux-x86_64.tar.xz"_s }));
        // Once more changes nothing and fetches nothing, and neither does a check that fails.
        QCOMPARE(bench.check(), Status::Ready);
        QCOMPARE(bench.fetched(), 2);
        bench.server.answers.remove(u"/latest"_s);
        QCOMPARE(bench.check(), Status::Ready);
        bool isGoingOn = false;
        bench.updater->finish([&]() { isGoingOn = true; });
        QVERIFY(isGoingOn);
    }

    void aYoungReleaseWaits_data()
    {
        QTest::addColumn<int>("published");                 // Hours ago
        QTest::addColumn<int>("built");
        QTest::addColumn<bool>("comes");
        QTest::newRow("both old") << 25 << 30 << true;
        QTest::newRow("just published") << 23 << 100 << false;
        QTest::newRow("published date is a lie") << 100 << 23 << false;
        QTest::newRow("in the future") << -5 << 100 << false;
    }

    void aYoungReleaseWaits()
    {
        QFETCH(const int, published);
        QFETCH(const int, built);
        QFETCH(const bool, comes);
        Bench bench;
        bench.proof.signedAt = bench.now.addSecs(-3600 * built);
        bench.publish(u"9.1.0"_s, bench.now.addSecs(-3600 * published));
        bench.start();
        QCOMPARE(bench.check(), comes ? Status::Ready : Status::Available);
        QVERIFY(bench.updater->info().canInstall);
        if (comes) { return; }
        QVERIFY(bench.log->calls.isEmpty());                // At most the proof was fetched.
        QCOMPARE(bench.install(), Status::Ready);           // Whoever wants it now gets it.
    }

    void aServerWithoutAClock()
    {
        Bench bench;
        bench.server.answers[u"/latest"_s].headers.clear();
        bench.start();
        QCOMPARE(bench.check(), Status::Available);
        QCOMPARE(bench.fetched(), 0);
    }

    void believesNoDoubt_data()
    {
        QTest::addColumn<update::Doubt>("doubt");
        QTest::addColumn<Status>("status");
        QTest::newRow("wrong") << update::Doubt::Wrong << Status::Altered;
        QTest::newRow("unknown") << update::Doubt::Unknown << Status::Available;
    }

    void believesNoDoubt()
    {
        QFETCH(const update::Doubt, doubt);
        QFETCH(const Status, status);
        Bench bench;
        bench.proof.doubt = doubt;                          // It even names the right hash.
        bench.start();
        QCOMPARE(bench.check(), status);
        QVERIFY(!bench.updater->info().canInstall);
        QCOMPARE(bench.fetched(), 1);
        QCOMPARE(bench.install(), status);                  // Nor on a click.
        QCOMPARE(bench.check(), status);
        QCOMPARE(bench.fetched(), 1);
        QVERIFY(bench.log->calls.isEmpty());
    }

    void withoutAProof()
    {
        Bench bench;
        bench.server.answers.remove(u"/download/v9.1.0/proof.json"_s);
        bench.start();
        QCOMPARE(bench.check(), Status::Available);
        QVERIFY(!bench.updater->info().canInstall);
        QCOMPARE(bench.updater->releasePage().path(), u"/ZevosSky/Comms-hub2/releases/tag/v9.1.0"_s);
        QVERIFY(bench.log->calls.isEmpty());
    }

    void aProofWithoutTheFile()
    {
        Bench bench;
        bench.proof.files.remove(update::fileName(update::Package::Archive, u"9.1.0"_s));
        bench.start();
        QCOMPARE(bench.check(), Status::Available);
        QVERIFY(!bench.updater->info().canInstall && bench.log->calls.isEmpty());
    }

    void anotherFileUnderItsName()
    {
        Bench bench;
        bench.server.answers[u"/download/v9.1.0/"_s + update::fileName(update::Package::Archive, u"9.1.0"_s)].body = "something else";
        bench.start();
        QCOMPARE(bench.check(), Status::Altered);
        QVERIFY(bench.updater->ready().isEmpty() && bench.log->prepared.isEmpty() && !bench.updater->info().canInstall);
        const qsizetype sofar = bench.fetched();
        QCOMPARE(bench.check(), Status::Altered);
        QCOMPARE(bench.fetched(), sofar);
    }

    void onlyAWholeNumberIsInstalled_data()
    {
        QTest::addColumn<QJsonObject>("changes");
        const auto row = [](const char* name, const char* key, const QJsonValue& value)
        {
            QTest::newRow(name) << QJsonObject { { QString::fromLatin1(key), value } };
        };
        row("a suffix", "tag_name", u"v9.1.0-beta"_s);
        row("no v", "tag_name", u"9.1.0"_s);
        row("large V", "tag_name", u"V9.1.0"_s);
        row("two numbers", "tag_name", u"v9.1"_s);
        row("a zero in front", "tag_name", u"v9.01.0"_s);
        row("a blank", "tag_name", u"v9.1.0 "_s);
        row("a draft", "draft", true);
        row("a trial version", "prerelease", true);
    }

    void onlyAWholeNumberIsInstalled()
    {
        QFETCH(const QJsonObject, changes);
        Bench bench;
        for (auto it = changes.begin(); it != changes.end(); ++it) { bench.release[it.key()] = it.value(); }
        bench.answerLatest();
        bench.start();
        QCOMPARE(bench.check(), Status::Available);
        QVERIFY(!bench.updater->info().canInstall);
        bench.updater->install();
        QCOMPARE(bench.fetched(), 0);
    }

    void neverAnOlderOne()
    {
        for (const QString& number : { u"1.9.9"_s, QString::fromLatin1(version()) })
        {
            Bench bench;
            bench.publish(number, bench.now.addDays(-9));
            bench.start();
            QCOMPARE(bench.check(), Status::UpToDate);
            QCOMPARE(bench.install(), Status::UpToDate);
            QCOMPARE(bench.fetched(), 0);
        }
    }

    void notWhatHasFailedHere()
    {
        Bench bench;
        bench.log->refused = u"9.1.0"_s;
        bench.start();
        QCOMPARE(bench.check(), Status::Available);
        QVERIFY(!bench.updater->info().canInstall);
        QCOMPARE(bench.fetched(), 0);
        bench.publish(u"9.1.1"_s, bench.now.addDays(-2));
        QCOMPARE(bench.check(), Status::Ready);
        QCOMPARE(bench.updater->ready(), u"9.1.1"_s);
    }

    void withTheSettingOff()
    {
        Bench bench;
        bench.start(false);
        QCOMPARE(bench.check(), Status::Available);
        QCOMPARE(bench.fetched(), 0);
        QVERIFY(bench.updater->info().canInstall && bench.updater->info().isByItself);
        const Server::Answer latest = bench.server.answers.take(u"/latest"_s);
        QCOMPARE(bench.check(), Status::Available);         // A look that fails does not hide what is known.
        bench.server.answers[u"/latest"_s] = latest;
        QCOMPARE(bench.install(), Status::Ready);
        bench.updater->setByItself(true);
        bench.updater->setByItself(false);                  // What the user has asked for stays.
        QCOMPARE(bench.status(), Status::Ready);
    }

    void switchedOffLater()
    {
        Bench bench;
        bench.start();
        QCOMPARE(bench.check(), Status::Ready);
        bench.updater->setByItself(false);
        QCOMPARE(bench.status(), Status::Available);
        QVERIFY(bench.log->calls.contains(u"drop"_s) && bench.log->prepared.isEmpty());
    }

    void switchedOffOnTheWay()
    {
        Bench bench;
        bench.log->waits = true;
        bench.start();
        bench.updater->check();
        QTRY_COMPARE(bench.status(), Status::Installing);
        // An installer that is under way goes on alone, so it is waited for. Otherwise the version would come after all.
        bench.updater->setByItself(false);
        QTest::qWait(50);
        QVERIFY(!bench.log->isStopped);
        bench.log->waits = false;
        QTRY_COMPARE(bench.status(), Status::Available);
        QVERIFY(bench.log->calls.contains(u"drop"_s) && bench.log->prepared.isEmpty());

        bench.log->waits = true;                            // And on again before it was done.
        bench.updater->setByItself(true);
        QTRY_COMPARE(bench.status(), Status::Installing);
        bench.updater->setByItself(false);
        bench.updater->setByItself(true);
        bench.log->waits = false;
        QTRY_COMPARE(bench.status(), Status::Ready);
    }

    void switchedOffWhileItComes()
    {
        Bench bench;
        bench.server.answers[u"/download/v9.1.0/proof.json"_s].fault = Server::Answer::Fault::Silent;
        bench.start();
        bench.updater->check();
        QTRY_COMPARE(bench.status(), Status::Fetching);
        bench.updater->setByItself(false);
        QCOMPARE(bench.status(), Status::Available);
        QVERIFY(bench.updater->info().canInstall);
    }

    void notInTheMiddleOfACall()
    {
        Bench bench;
        bench.isQuiet = false;
        bench.start();
        QCOMPARE(bench.check(), Status::Available);
        QCOMPARE(bench.fetched(), 0);
        bench.isQuiet = true;
        QCOMPARE(bench.check(), Status::Ready);
    }

    void aReleaseThatIsTakenBack()
    {
        Bench bench;
        bench.start();
        QCOMPARE(bench.check(), Status::Ready);
        bench.publish(u"1.0.0"_s, bench.now.addDays(-9));   // "Latest" is the one before again.
        QCOMPARE(bench.check(), Status::UpToDate);
        QVERIFY(bench.log->calls.contains(u"drop"_s) && bench.updater->ready().isEmpty());
    }

    void aReleaseThatIsTakenBackForOneInBetween()
    {
        Bench bench;
        bench.publish(u"9.2.0"_s, bench.now.addDays(-2));
        bench.start();
        QCOMPARE(bench.check(), Status::Ready);
        bench.publish(u"9.1.0"_s, bench.now);               // Too young to come by itself.
        QCOMPARE(bench.check(), Status::Available);
        QVERIFY(bench.log->prepared.isEmpty());             // The next start would have brought 9.2.0 all the same.
        QCOMPARE(bench.updater->info().latestVersion, u"9.1.0"_s);
        QCOMPARE(bench.install(), Status::Ready);
        QCOMPARE(bench.updater->ready(), u"9.1.0"_s);
    }

    void aReleaseThatIsTakenBackWhileItIsPrepared()
    {
        Bench bench;
        bench.log->waits = true;
        bench.start();
        bench.updater->check();
        QTRY_COMPARE(bench.status(), Status::Installing);
        bench.publish(u"1.0.0"_s, bench.now.addDays(-9));
        bench.updater->check();
        QTRY_COMPARE(bench.server.requests.last(), u"/latest"_s);
        QTest::qWait(50);
        bench.log->waits = false;
        QTest::qWait(100);
        QTRY_COMPARE(bench.status(), Status::UpToDate);
        QVERIFY(bench.log->prepared.isEmpty() && bench.updater->ready().isEmpty());
    }

    void saysThatItCouldNotAsk()
    {
        Bench bench;
        bench.publish(QString::fromLatin1(version()), bench.now.addDays(-9));
        bench.start();
        QCOMPARE(bench.check(), Status::UpToDate);
        bench.server.answers.remove(u"/latest"_s);
        QCOMPARE(bench.check(), Status::Failed);            // Not "up to date" from yesterday.
        QVERIFY(!bench.updater->info().message.isEmpty());
        bench.answerLatest();
        QCOMPARE(bench.check(), Status::UpToDate);
    }

    void notWhileThisOneIsNewItself()
    {
        Bench bench;
        bench.log->isOnTrial = true;
        bench.start();
        QCOMPARE(bench.check(), Status::Available);
        QCOMPARE(bench.fetched(), 0);                       // open() would clear away the only way back.
        bench.log->isOnTrial = false;
        QTRY_COMPARE(bench.status(), Status::Ready);        // Without another check.
    }

    void aNewerOneTakesItsPlace()
    {
        Bench bench;
        bench.start();
        QCOMPARE(bench.check(), Status::Ready);
        bench.publish(u"9.2.0"_s, bench.now.addDays(-2));
        QCOMPARE(bench.check(), Status::Ready);
        QCOMPARE(bench.updater->ready(), u"9.2.0"_s);
    }

    void aLostConnectionIsTriedAgain()
    {
        const QString path = u"/download/v9.1.0/"_s + update::fileName(update::Package::Archive, u"9.1.0"_s);
        Bench bench;
        bench.server.answers[path].fault = Server::Answer::Fault::CutOff;
        bench.start();
        QCOMPARE(bench.check(), Status::Available);
        QVERIFY(bench.updater->info().message.isEmpty());   // Nobody has asked for it.
        QCOMPARE(bench.install(), Status::Available);
        QVERIFY(!bench.updater->info().message.isEmpty());
        bench.server.answers[path].fault = Server::Answer::Fault::None;
        QCOMPARE(bench.check(), Status::Ready);
    }

    void whatDoesNotWorkIsNotDoneOverAndOver()
    {
        Bench bench;
        bench.log->prepareProblem = u"The disk is full."_s;
        bench.start();
        QCOMPARE(bench.check(), Status::InstallFailed);
        QCOMPARE(bench.updater->info().message, u"The disk is full."_s);
        const qsizetype sofar = bench.fetched();
        QCOMPARE(bench.check(), Status::InstallFailed);
        QCOMPARE(bench.fetched(), sofar);
        QVERIFY(!bench.updater->releasePage().isEmpty());

        bench.start();                                      // Nor after the next start of the program, but on a click.
        QCOMPARE(bench.check(), Status::Available);
        QCOMPARE(bench.fetched(), sofar);
        QVERIFY(bench.updater->info().canInstall);
        bench.log->prepareProblem.clear();
        QCOMPARE(bench.install(), Status::Ready);

        bench.log->prepared.clear();
        bench.publish(u"9.2.0"_s, bench.now.addDays(-2));
        bench.start();
        QCOMPARE(bench.check(), Status::Ready);
    }

    void fetchesNothingWithoutRoomForAllOfIt()
    {
        const QTemporaryDir folder;
        Bench bench;
        bench.file = QByteArray(512 * 1024, 'a');
        bench.publish(u"9.1.0"_s, bench.now.addDays(-2));
        bench.log->folder = folder.path();
        bench.log->room = std::numeric_limits<int>::max();  // No disk has a petabyte free.
        bench.start();
        QCOMPARE(bench.check(), Status::InstallFailed);
        QCOMPARE(bench.updater->info().message, u"There is not enough room on the disk."_s);
        QVERIFY(bench.log->written.isEmpty());
        bench.log->room = 3;
        QCOMPARE(bench.install(), Status::Ready);
    }

    void whatIsAlteredStaysAltered()
    {
        Bench bench;
        bench.server.answers[u"/download/v9.1.0/"_s + update::fileName(update::Package::Archive, u"9.1.0"_s)].body = "something else";
        bench.start();
        QCOMPARE(bench.check(), Status::Altered);
        const qsizetype sofar = bench.fetched();
        bench.start();
        QCOMPARE(bench.check(), Status::Altered);
        QVERIFY(!bench.updater->info().canInstall);
        QCOMPARE(bench.install(), Status::Altered);
        QCOMPARE(bench.fetched(), sofar);
        bench.publish(u"9.2.0"_s, bench.now.addDays(-2));
        QCOMPARE(bench.check(), Status::Ready);
    }

    void aPackageIsOnlyInstalledOnAClick()
    {
        Bench bench;
        bench.log->byItself = false;
        bench.start();
        QCOMPARE(bench.check(), Status::Available);
        QCOMPARE(bench.fetched(), 0);
        QVERIFY(bench.updater->info().canInstall && !bench.updater->info().isByItself);
        QCOMPARE(bench.install(), Status::Ready);
        QVERIFY(bench.server.requests.last().endsWith(u".deb"_s));
        QCOMPARE(bench.log->proof, QByteArray("the proof of 9.1.0"));

        bool isGoingOn = false;
        const auto finish = [&]()
        {
            QSignalSpy changes(bench.updater.get(), &Updater::changed);
            bench.updater->finish([&]() { isGoingOn = true; });
            return bench.settle(changes);
        };
        bench.log->cancels = true;                          // The box for the password was closed.
        QCOMPARE(finish(), Status::Ready);
        QVERIFY(!isGoingOn);
        bench.log->cancels = false;
        QCOMPARE(finish(), Status::Ready);
        QVERIFY(isGoingOn && bench.updater->info().isInstalled);

        // The user has something to finish before the restart. That one asks for no password any more, and no check gets in its way.
        const qsizetype asked = bench.log->calls.count(u"finish"_s);
        QCOMPARE(bench.check(), Status::Ready);
        isGoingOn = false;
        bench.updater->finish([&]() { isGoingOn = true; });
        QVERIFY(isGoingOn);
        QCOMPARE(bench.log->calls.count(u"finish"_s), asked);
    }

    void aPackageThatIsRefused()
    {
        Bench bench;
        bench.log->byItself = false;
        bench.log->finishProblem = u"No."_s;
        bench.start();
        bench.check();
        QCOMPARE(bench.install(), Status::Ready);
        QSignalSpy changes(bench.updater.get(), &Updater::changed);
        bench.updater->finish([]() { QFAIL("It was not installed"); });
        QCOMPARE(bench.settle(changes), Status::InstallFailed);
    }

    void withoutAWay()
    {
        Bench bench;
        Updater::Parts parts;
        parts.source = sourceOf(bench.server);
        bench.updater = std::make_unique<Updater>(std::move(parts));
        QCOMPARE(bench.check(), Status::Available);
        QVERIFY(!bench.updater->info().canInstall && !bench.updater->info().isByItself);
        QCOMPARE(bench.install(), Status::Available);
        bench.updater->setByItself(false);
        QCOMPARE(bench.fetched(), 0);
    }

    /** release.yml refuses every file with these words in it, so they may be in no other build. */
    void onlyABuildForTestsSaysSo()
    {
        QVERIFY(update::Source::ours().mark.isEmpty());
        for (const QString& name : { u"comms-hub"_s, u"comms-hub.exe"_s, u"comms-hub.dll"_s, u"comms-hub/comms-hub"_s })
        {
            QFile program(QCoreApplication::applicationDirPath() + u'/' + name);
            if (QFileInfo(program).isFile() && program.open(QIODevice::ReadOnly)) { QVERIFY2(!program.readAll().contains("TEST UPDATES"), qPrintable(name)); }
        }
    }

    // ---------------------------------------------------------------------------------------------- the way back

    void bringsTheSignInsBack_data()
    {
        QTest::addColumn<QByteArray>("after");              // What the failed version has left of the file.
        QTest::addColumn<QByteArray>("expected");
        const QByteArray before = "SQLite format 3..last_compatible_version24..";
        const QByteArray used = "SQLite format 3..last_compatible_version24.. and a new cookie";
        const QByteArray changed = "SQLite format 3..last_compatible_version24..last_compatible_version25..";
        QTest::newRow("a format of its own") << changed << before;
        QTest::newRow("gone") << QByteArray() << before;
        QTest::newRow("the same format") << used << used;
    }

    void bringsTheSignInsBack()
    {
        QFETCH(const QByteArray, after);
        QFETCH(const QByteArray, expected);
        const QTemporaryDir folder;
        const QString data = folder.path() + u"/gmail/data"_s;
        QVERIFY(QDir().mkpath(data) && QDir().mkpath(folder.path() + u"/empty/data"_s));
        const auto put = [&](const QString& name, const QByteArray& text)
        {
            QFile file(data + u'/' + name);
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(text) == text.size());
        };
        const auto look = [&](const QString& name)
        {
            QFile file(data + u'/' + name);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        put(u"Cookies"_s, "SQLite format 3..last_compatible_version24..");
        put(u"Cookies-journal"_s, "a power cut");
        spare::keep(folder.path(), u"2.0.3"_s);
        QCOMPARE(QFile::permissions(data + u"/Cookies.2.0.3"_s), QFile::permissions(data + u"/Cookies"_s));
        QFile::remove(data + u"/Cookies"_s);
        if (!after.isEmpty()) { put(u"Cookies"_s, after); }
        put(u"Cookies-journal"_s, "of the new one");
        spare::keep(folder.path(), u"2.0.3"_s);             // The second try.
        spare::settle(folder.path(), u"2.0.3"_s);
        QCOMPARE(look(u"Cookies"_s), expected);
        QCOMPARE(look(u"Cookies-journal"_s), expected == after ? QByteArray("of the new one") : QByteArray("a power cut"));
        QCOMPARE(QDir(data).entryList(QDir::Files | QDir::Hidden), (QStringList { u"Cookies"_s, u"Cookies-journal"_s }));

        // The new one runs well. Then its file is the right one, however much it has changed.
        spare::keep(folder.path(), u"2.0.3"_s);
        put(u"Cookies"_s, "last_compatible_version30");
        spare::settle(folder.path(), u"2.1.0"_s);
        QCOMPARE(look(u"Cookies"_s), QByteArray("last_compatible_version30"));
        QCOMPARE(QDir(data).entryList(QDir::Files | QDir::Hidden), (QStringList { u"Cookies"_s, u"Cookies-journal"_s }));
        spare::keep(folder.path(), u"../../x"_s);
        QCOMPARE(QDir(data).entryList(QDir::Files | QDir::Hidden).size(), 2);
    }

    void endsWhileItWorks()
    {
        Bench bench;
        bench.log->waits = true;
        bench.start();
        bench.updater->check();
        QTRY_COMPARE(bench.status(), Status::Installing);
        QElapsedTimer timer;
        timer.start();
        bench.updater.reset();
        QVERIFY(timer.elapsed() < 2000);

        bench.server.answers[u"/download/v9.1.0/proof.json"_s].fault = Server::Answer::Fault::Silent;
        bench.start();
        bench.updater->check();
        QTRY_COMPARE(bench.status(), Status::Fetching);
        bench.updater.reset();
        QTest::qWait(50);
    }

#ifndef Q_OS_WIN
    // --------------------------------------------------------------------------------------------- the ways of Linux

    void init()
    {
        m_folder = std::make_unique<QTemporaryDir>();
        m_root = path(u"/comms-hub-native"_s);
        write(m_root + u"/bin/comms-hub"_s, "#!/bin/sh\necho 'Comms Hub 2.0.0'\n", true);
        write(m_root + u"/bin/package.txt"_s, "archive\n");
        list(m_root);
    }

    void unpacksBesideTheOldOne()
    {
        ArchiveWay way(copy());
        QVERIFY(ArchiveWay::isPossible(copy()));
        QCOMPARE(run(way, archive()), QString());
        QCOMPARE(way.prepared(), u"9.1.0"_s);
        const update::State state = update::readState(copy().hidden);
        QCOMPARE(state, (update::State { "9.1.0", version(), {}, {}, {}, 0 }));
        update::changeState(copy().root, [](update::State& now) { now.failed = "9.1.0"; return true; });
        QCOMPARE(way.prepared(), QString());                // The next start would not take it.
        std::filesystem::remove(copy().root / update::StateFile);
        std::filesystem::remove(copy().root / "state.lock");
        QVERIFY(!update::hasForeignFiles(copy().hidden));
        QCOMPARE(QDir(m_folder->path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot),
                 (QStringList { u".comms-hub-native.update"_s, u"comms-hub-native"_s }));
        QCOMPARE(run(way, archive()), QString());           // Once more over it.
        way.drop();
        QVERIFY(way.prepared().isEmpty() && !std::filesystem::exists(copy().hidden));
        QVERIFY(ArchiveWay::isPossible(copy()));
    }

    /** What a folder says about itself counts only when it is newer, was made by the version that runs, and has not been tried yet. */
    void believesOnlyWhatFits()
    {
        ArchiveWay way(copy());
        QCOMPARE(run(way, archive()), QString());
        const auto says = [&](const update::State& state) { return update::replaceText(copy().hidden / update::StateFile, update::formatState(state)); };
        for (const update::State& other : { update::State { "0.0.1", version(), {}, {}, {}, 0 }, update::State { version(), version(), {}, {}, {}, 0 },
                                            update::State { "9.1.0", "0.0.1", {}, {}, {}, 0 }, update::State { "9.1.0", version(), {}, {}, {}, 1 } })
        {
            QVERIFY(says(other));
            QCOMPARE(way.prepared(), QString());
        }
        QVERIFY(says({ "9.1.0", version(), {}, {}, {}, 0 }));
        QCOMPARE(way.prepared(), u"9.1.0"_s);
    }

    void unpacksNothingElse()
    {
        ArchiveWay way(copy());
        bool isWrong = false;
        QVERIFY(!run(way, archive(), sha256("something else"), &isWrong).isEmpty());
        QVERIFY(isWrong && way.prepared().isEmpty());
        QCOMPARE(QDir(QString::fromStdString(copy().hidden.string())).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot), QStringList());
    }

    void marksNothingThatDoesNotStart_data()
    {
        QTest::addColumn<QByteArray>("program");
        QTest::newRow("a library is missing") << QByteArray("#!/bin/sh\necho 'error while loading shared libraries' >&2\nexit 127\n");
        QTest::newRow("another version") << QByteArray("#!/bin/sh\necho 'Comms Hub 9.0.0'\n");
        QTest::newRow("no program") << QByteArray("nothing");
    }

    void marksNothingThatDoesNotStart()
    {
        QFETCH(const QByteArray, program);
        ArchiveWay way(copy());
        QVERIFY(!run(way, archive(program)).isEmpty());
        QVERIFY(way.prepared().isEmpty());
        QVERIFY(!std::filesystem::exists(copy().hidden));   // Three hundred megabytes, maybe on a disk that is full.
        QCOMPARE(run(way, archive()), QString());
    }

    void endedInTheMiddleOfTheList()
    {
        // It is the first file of an archive, and by it the rest is cleared away.
        ArchiveWay way(copy());
        QCOMPARE(run(way, archive()), QString());
        const QString hidden = QString::fromStdString(copy().hidden.string());
        const QByteArray whole = read(hidden + u"/files.txt"_s);
        for (const qsizetype length : { qsizetype(0), qsizetype(70), whole.indexOf('\n') + 1 })
        {
            QVERIFY(QDir(hidden).removeRecursively());
            write(hidden + u"/files.txt"_s, whole.first(length));
            QFile::setPermissions(hidden, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            QCOMPARE(run(way, archive()), QString());
        }
        way.drop();
        write(hidden + u"/files.txt"_s, "a list");           // Somebody else's, and there is more.
        write(hidden + u"/mine.txt"_s, "the user's");
        QFile::setPermissions(hidden, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QVERIFY(!run(way, archive()).isEmpty());
        QCOMPARE(read(hidden + u"/files.txt"_s), QByteArray("a list"));
    }

    void keepsTheWayBack()
    {
        ArchiveWay way(copy());
        QCOMPARE(run(way, archive()), QString());
        update::replaceText(copy().hidden / update::StateFile, "current 1.9.0\n");
        update::replaceText(copy().root / update::StateFile, "current 2.0.0\nbefore 1.9.0\ntries 1\n");
        QVERIFY(way.isOnTrial());
        QVERIFY(!way.open(u"9.1.0"_s, {}).isEmpty());
        way.tidy();
        way.drop();
        QCOMPARE(update::readState(copy().hidden).current, std::string("1.9.0"));
        QVERIFY(std::filesystem::exists(copy().hidden / "bin/comms-hub"));
        update::replaceText(copy().root / update::StateFile, "current 2.0.0\nbefore 1.9.0\n");
        way.tidy();
        QVERIFY(!std::filesystem::exists(copy().hidden));
    }

    void aDamagedArchive()
    {
        ArchiveWay way(copy());
        const QByteArray whole = archive();
        QVERIFY(!run(way, whole.first(whole.size() - 40)).isEmpty());
        QVERIFY(way.prepared().isEmpty());
        QCOMPARE(run(way, whole), QString());               // What was unpacked by then was in the way of nothing.
    }

    void withoutXz()
    {
        const auto back = qScopeGuard([places = qgetenv("PATH")]() { qputenv("PATH", places); });
        qputenv("PATH", m_folder->path().toUtf8());
        ArchiveWay way(copy());
        QCOMPARE(way.open(u"9.1.0"_s, {}), u"It cannot be unpacked without the program xz."_s); // So nothing is fetched.
        QVERIFY(!std::filesystem::exists(copy().hidden) && ArchiveWay::isPossible(copy()));
    }

    void unpacksNothingHuge()
    {
        constexpr qint64 Limit = 8 * 1024 * 1024;
        ArchiveWay way(copy(), Limit);
        const QByteArray huge = archive(Program, 20 * Limit);
        QVERIFY2(huge.size() < Limit / 50, qPrintable(QString::number(huge.size())));
        QCOMPARE(run(way, huge), u"It is far too large."_s);
        QVERIFY(way.prepared().isEmpty() && !std::filesystem::exists(copy().hidden));
        QCOMPARE(run(way, archive()), QString());

        // It is ended while it grows, and not only once all of it lies there: with this xz the end does not come.
        const SlowXz xz(path(u"/places"_s));
        QElapsedTimer timer;
        timer.start();
        QCOMPARE(run(way, huge), u"It is far too large."_s);
        QVERIFY(timer.elapsed() < 15000);
        QVERIFY(way.prepared().isEmpty() && !std::filesystem::exists(copy().hidden));
    }

    /** A tar that went on alone would write into the folder while the next start clears it away. */
    void unpackingEndsWithTheProgram()
    {
#ifdef Q_OS_LINUX
        write(path(u"/whole.tar.xz"_s), archive());
        const SlowXz xz(path(u"/places"_s));
        QProcess program;
        startSelf(program, { UnpackSwitch, m_root, path(u"/whole.tar.xz"_s) });
        QTRY_VERIFY(QFile::exists(path(u"/.comms-hub-native.update/bin/package.txt"_s)));
        const QByteArray tar = read(u"/proc/%1/task/%1/children"_s.arg(program.processId())).trimmed();
        const auto isRunning = [&tar]()
        {
            const QByteArray state = read(u"/proc/%1/stat"_s.arg(QString::fromLatin1(tar)));
            return state.contains(" (tar) ") && !state.contains(" (tar) Z");
        };
        QVERIFY2(isRunning(), tar);
        program.kill();
        QVERIFY(program.waitForFinished());
        QTRY_VERIFY(!isRunning());
#else
        QSKIP("Linux only");
#endif
    }

    void whereAnArchiveCannotBeReplaced()
    {
        write(m_root + u"/data/config.json"_s, "{}");
        QVERIFY(!ArchiveWay::isPossible(copy()));
        QFile::remove(m_root + u"/data/config.json"_s);
        QVERIFY(ArchiveWay::isPossible(copy()));
        const QString above = m_folder->path();
        QFile::setPermissions(above, QFile::permissions(above) | QFile::WriteOther);
        QVERIFY(!ArchiveWay::isPossible(copy()));
        QFile::setPermissions(above, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        if (::geteuid() != 0)
        {
            QFile::setPermissions(above, QFile::ReadOwner | QFile::ExeOwner);
            ArchiveWay way(copy());
            QVERIFY(!way.open(u"9.1.0"_s, {}).isEmpty());
            QFile::setPermissions(above, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
        write(m_root + u"/bin/package.txt"_s, "deb\n");
        QVERIFY(!ArchiveWay::isPossible(copy()));
    }

    void leavesAHiddenFolderThatIsNotOurs()
    {
        write(path(u"/.comms-hub-native.update/mine.txt"_s), "the user's");
        ArchiveWay way(copy());
        QVERIFY(!way.open(u"9.1.0"_s, {}).isEmpty());
        way.tidy();
        QVERIFY(QFile::exists(path(u"/.comms-hub-native.update/mine.txt"_s)));
    }

    void handsAPackageOver_data()
    {
        QTest::addColumn<int>("code");
        QTest::addColumn<bool>("isGood");
        QTest::addColumn<bool>("isCancelled");
        QTest::newRow("installed") << 0 << true << false;
        QTest::newRow("dismissed") << 126 << true << true;
        QTest::newRow("not allowed") << 127 << false << false;
        QTest::newRow("not proven") << 2 << false << false;
        QTest::newRow("refused") << 4 << false << false;
    }

    void handsAPackageOver()
    {
        QFETCH(const int, code);
        QFETCH(const bool, isGood);
        QFETCH(const bool, isCancelled);
        const QString pkexec = path(u"/pkexec"_s);
        const QByteArray said = path(u"/said"_s).toUtf8();
        const QByteArray got = path(u"/got"_s).toUtf8();
        write(pkexec, "#!/bin/sh\necho \"$#$1\" > '" + said + "'\ncat > '" + got + "'\nsleep 0.3\nexit " + QByteArray::number(code) + "\n", true);
        PackageWay way(update::Package::Deb, u"/helper"_s, pkexec);
        const QByteArray proof(70000, 'p');
        const QByteArray package(300000, 'd');
        QCOMPARE(way.open(u"9.1.0"_s, proof), QString());
        QCOMPARE(way.file()->write(package), package.size());
        bool isWrong = false;
        const std::atomic_bool stop = false;
        QVERIFY(!way.prepare(u"9.1.0"_s, sha256("else"), stop, isWrong).isEmpty() && isWrong && way.prepared().isEmpty());
        QCOMPARE(way.prepare(u"9.1.0"_s, sha256(package), stop, isWrong), QString());
        QCOMPARE(way.prepared(), u"9.1.0"_s);
        bool wasCancelled = false;
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            QCOMPARE(way.finish(stop, wasCancelled).isEmpty(), isGood);
            QCOMPARE(wasCancelled, isCancelled);
            QByteArray length(4, Qt::Uninitialized);
            qToBigEndian(quint32(proof.size()), length.data());
            QCOMPARE(read(path(u"/got"_s)), "9.1.0\n" + length + proof + package);
            QCOMPARE(read(path(u"/said"_s)), QByteArray("1/helper\n"));
        }
    }

public:
    /** For unpackingEndsWithTheProgram(), in a program of its own. */
    static int unpack(const QString& root, const QString& archive)
    {
        ArchiveWay way(update::copyAt(update::Path((root + u"/bin/comms-hub"_s).toStdString())));
        return run(way, read(archive)).isEmpty() ? 0 : 1;
    }

private:
    /** While it lives, the xz that is found first hands out all there is, and then does not end for 20 seconds. */
    class SlowXz
    {
    public:
        explicit SlowXz(const QString& folder) : m_pid(folder + u"/pid"_s)
        {
            write(folder + u"/xz"_s, "#!/bin/sh\necho $$ > '" + m_pid.toUtf8() + "'\nPATH='" + m_places + "'\nxz \"$@\"\nexec sleep 20\n", true);
            qputenv("PATH", folder.toUtf8() + ':' + m_places);
        }
        ~SlowXz()
        {
            qputenv("PATH", m_places);
            // Or ctest waits for it, because it holds the output of this test.
            if (const pid_t pid = read(m_pid).trimmed().toInt(); pid > 0) { ::kill(pid, SIGKILL); }
        }

    private:
        QByteArray m_places = qgetenv("PATH");
        QString m_pid;
    };

    QString path(const QString& name) const { return m_folder->path() + name; }
    update::Copy copy() const { return update::copyAt(update::Path((m_root + u"/bin/comms-hub"_s).toStdString())); }

    static QByteArray read(const QString& name)
    {
        QFile file(name);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static void write(const QString& name, const QByteArray& text, bool isProgram = false)
    {
        QVERIFY(QDir().mkpath(QFileInfo(name).path()));
        QFile file(name);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(text) == text.size());
        if (isProgram) { file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner); }
    }
    static void list(const QString& folder)
    {
        QFile::remove(folder + u"/files.txt"_s);
        QByteArray lines;
        QDirIterator files(folder, QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext())
        {
            const QString file = files.next();
            lines += sha256(read(file)).toHex() + ' ' + file.sliced(folder.size() + 1).toUtf8() + '\n';
        }
        write(folder + u"/files.txt"_s, lines);
    }

    static constexpr const char* Program = "#!/bin/sh\nsleep 0.3\necho 'Comms Hub 9.1.0'\n"; // A real one takes its time, too.

    /** As build-packages.sh makes it: the list first, for by it the rest is cleared away. Else each disk has an order of its own. */
    QByteArray archive(const QByteArray& program = Program, qint64 zeros = 0) const
    {
        const QTemporaryDir work;
        const QString folder = work.path() + u"/comms-hub-native"_s;
        write(folder + u"/bin/comms-hub"_s, program, true);
        write(folder + u"/bin/package.txt"_s, "archive\n");
        write(folder + u"/lib/libone.so"_s, QByteArray(100000, 'l') + program);
        if (zeros > 0) { write(folder + u"/lib/libzero.so"_s, QByteArray(zeros, '\0')); }
        list(folder);
        QProcess tar;
        tar.start(u"tar"_s, { u"-C"_s, work.path(), u"-cJf"_s, u"-"_s, u"comms-hub-native/files.txt"_s, u"--exclude=comms-hub-native/files.txt"_s, u"comms-hub-native"_s });
        return tar.waitForFinished() ? tar.readAllStandardOutput() : QByteArray();
    }

    /** The way of an update from the opened file to the mark. */
    static QString run(ArchiveWay& way, const QByteArray& data, QByteArray hash = {}, bool* isWrong = nullptr)
    {
        if (hash.isEmpty()) { hash = sha256(data); }
        if (const QString problem = way.open(u"9.1.0"_s, {}); !problem.isEmpty()) { return problem; }
        if (way.file()->write(data) != data.size()) { return u"not written"_s; }
        bool isOther = false;
        const std::atomic_bool stop = false;
        const QString problem = way.prepare(u"9.1.0"_s, hash, stop, isWrong ? *isWrong : isOther);
        way.close();
        return problem;
    }

    std::unique_ptr<QTemporaryDir> m_folder;
    QString m_root;
#endif
};

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
#ifndef Q_OS_WIN
    if (const QStringList given = QCoreApplication::arguments(); given.value(1) == UnpackSwitch) { return TestAppUpdate::unpack(given.value(2), given.value(3)); }
#endif
    TestAppUpdate test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_app_update.moc"
