/**
 * @file Updater.cpp
 * @brief See Updater.h.
 */
#include "app/Updater.h"

#include "core/Version.h"

#include <QNetworkInformation>
#include <QTimer>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr qint64 MaxProofBytes = 256 * 1024;
constexpr int TidyAfterMs = 5 * 60 * 1000;                  // Well after a new version has shown that it runs.

bool costsMoney()
{
    return QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Metered) && QNetworkInformation::instance()->isMetered();
}

} // namespace

Updater::Parts Updater::ownParts(const QString& dataFolder)
{
    Parts parts;
    if (update::canProve()) { parts.way = makeUpdateWay(dataFolder); }
    parts.readProof = [](const QByteArray& bundle, const QString& version) { return update::readProof(bundle, version); };
    return parts;
}

Updater::Updater(Parts parts, QObject* parent)
    : QObject(parent), m_parts(std::move(parts)),
      m_checker(nullptr, m_parts.endpoint.isEmpty() ? m_parts.source.latest : m_parts.endpoint, m_parts.source.isTest),
      m_fetch(nullptr, m_parts.limits)
{
    connect(&m_checker, &UpdateChecker::changed, this, &Updater::checked);
    connect(&m_fetch, &UpdateFetch::finished, this, [this](UpdateFetch::End end)
    {
        if (m_step == Step::Proof) { proofFetched(end); }
        else if (m_step == Step::File) { fileFetched(end); }
    });
    // Prepared last time, and the start since then could not take it: another copy was running.
    m_info.isByItself = canByItself();
    const QString prepared = m_parts.way ? m_parts.way->prepared() : QString();
    if (!prepared.isEmpty())
    {
        m_info.status = UpdateInfo::Status::Ready;
        m_info.latestVersion = prepared;
    }
}

Updater::~Updater()
{
    m_fetch.disconnect(this);
    m_fetch.cancel();
    joinAside();
    if (m_parts.way) { m_parts.way->close(); }
}

void Updater::joinAside()
{
    m_stop = true;
    if (m_aside.joinable()) { m_aside.join(); }
    m_stop = false;
}

void Updater::runAside(std::function<void()> work, std::function<void()> done)
{
    joinAside();
    m_aside = std::thread([this, work = std::move(work), done = std::move(done)]()
    {
        work();
        QMetaObject::invokeMethod(this, done, Qt::QueuedConnection); // The destructor waits for this thread, so `this` is still there.
    });
}

void Updater::check()
{
    m_checker.check();
}

void Updater::checkIfDue(qint64 everyMs)
{
    m_checker.checkIfDue(everyMs);
}

bool Updater::canInstall(const QString& version) const
{
    return m_parts.way && !version.isEmpty() && !m_givenUp.contains(version) && !isAltered(version)
        && !m_parts.way->refuses(version);
}

void Updater::show(UpdateInfo::Status status, const QString& message)
{
    m_info.status = status;
    m_info.message = message;
    m_info.canInstall = canInstall(m_release.installable);
    m_info.isByItself = canByItself();
    m_info.isInstalled = m_isInstalled;
    emit changed();
}

bool Updater::throwAway()
{
    if (m_step == Step::Prepare)
    {
        // An installer that is under way cannot be stopped half way: it would go on alone, and the version would come after all.
        m_isUnwanted = true;
        return false;
    }
    m_fetch.cancel();
    m_step = Step::None;
    if (m_parts.way) { m_parts.way->close(); m_parts.way->drop(); }
    return true;
}

void Updater::checked()
{
    const ReleaseAnswer& answer = m_checker.answer();
    const UpdateInfo::Status status = answer.info.status;
    const QString& latest = answer.info.latestVersion;
    if (status == UpdateInfo::Status::Checking || status == UpdateInfo::Status::Failed)
    {
        // What is known to be out stays known, and another look must not hide it.
        const bool knowsNewer = compareVersions(m_info.latestVersion, QString::fromLatin1(version())) > 0;
        if (m_step == Step::None && !knowsNewer) { show(status, answer.info.message); }
        else if (status == UpdateInfo::Status::Failed) { emit changed(); }
        return;
    }
    m_page = answer.page;
    // The release has been taken back, maybe for one in between. What has not run yet is not going to.
    const bool isTakenBack = status == UpdateInfo::Status::UpToDate || compareVersions(m_info.latestVersion, latest) > 0;
    if (isTakenBack && m_step != Step::Finish && !m_isInstalled && throwAway())
    {
        m_info = {};
        m_release = {};
    }
    if (m_step != Step::None) { emit changed(); return; }
    if (status == UpdateInfo::Status::UpToDate && !m_isInstalled)
    {
        m_info.latestVersion = latest;
        show(status);
        return;
    }
    if (m_isInstalled && compareVersions(latest, m_info.latestVersion) <= 0) { emit changed(); return; }
    const bool isSame = m_info.latestVersion == latest;
    m_release = answer;
    // Ready or given up: the same as before the check.
    const bool isSettled = m_info.status == UpdateInfo::Status::Ready || m_info.status == UpdateInfo::Status::InstallFailed;
    if (isSame && isSettled) { show(m_info.status, m_info.message); }
    else
    {
        m_isInstalled = false;
        m_info.latestVersion = latest;
        show(isAltered(m_release.installable) ? UpdateInfo::Status::Altered : UpdateInfo::Status::Available);
    }
    consider();
}

void Updater::consider()
{
    const QString version = m_release.installable;
    if (m_step != Step::None || m_info.status != UpdateInfo::Status::Available || !m_byItself || !canByItself() || !canInstall(version)) { return; }
    if (version == m_troubles.tried || costsMoney()) { return; }
    if (m_parts.way->isOnTrial())
    {
        QTimer::singleShot(m_parts.trialPauseMs, this, &Updater::consider);
        return;
    }
    // By GitHub's clock on both sides. The proof has a later time in it, and that one counts in the end.
    if (!m_release.askedAt.isValid() || m_release.publishedAt.msecsTo(m_release.askedAt) < m_parts.restMs) { return; }
    const auto now = [this, version]()
    {
        const bool isStillSo = m_step == Step::None && m_byItself && m_info.status == UpdateInfo::Status::Available && m_release.installable == version;
        if (!isStillSo) { return; }
        m_isWanted = false;
        begin();
    };
    if (m_parts.mayFetch) { m_parts.mayFetch(now); }
    else { now(); }
}

void Updater::install()
{
    if (m_step != Step::None || !canInstall(m_release.installable) || m_info.status == UpdateInfo::Status::Ready) { return; }
    m_isWanted = true;
    begin();
}

void Updater::setTroubles(const UpdateTroubles& troubles)
{
    m_troubles = troubles;
}

void Updater::setByItself(bool on)
{
    if (std::exchange(m_byItself, on) == on) { return; }
    if (on)
    {
        m_isUnwanted = false;
        consider();
        return;
    }
    if (m_isWanted || !canByItself() || !throwAway()) { return; }
    const bool wasOnItsWay = m_info.status == UpdateInfo::Status::Fetching || m_info.status == UpdateInfo::Status::Ready;
    if (wasOnItsWay) { show(UpdateInfo::Status::Available); }
}

void Updater::begin()
{
    m_version = m_release.installable;
    m_step = Step::Proof;
    m_isUnwanted = false;
    m_proof.clear();
    m_proofBuffer.close();
    m_proofBuffer.setBuffer(&m_proof);
    m_proofBuffer.open(QIODevice::WriteOnly);
    // The addresses are made here, from the number alone. What the answer of the server says about them is not even read.
    m_fetch.start(update::addressOf(update::ProofFile, m_version, m_parts.source), MaxProofBytes, m_proofBuffer, m_parts.source);
    show(UpdateInfo::Status::Fetching);
}

void Updater::stop(UpdateInfo::Status status, const QString& message)
{
    m_step = Step::None;
    if (m_parts.way) { m_parts.way->close(); }
    show(status, message);
}

void Updater::giveUp(const QString& message)
{
    m_troubles.altered = m_version;
    emit troubled(m_troubles);
    stop(UpdateInfo::Status::Altered, message);
}

void Updater::proofFetched(UpdateFetch::End end)
{
    m_proofBuffer.close();
    if (end == UpdateFetch::End::Unreachable)
    {
        stop(UpdateInfo::Status::Available, m_isWanted ? u"The release could not be reached. Try again later."_s : QString());
        return;
    }
    const update::Proof proof = end == UpdateFetch::End::Done ? m_parts.readProof(m_proof, m_version) : update::Proof();
    const QString file = update::fileName(m_parts.way->package(), m_version);
    m_sha256 = proof.files.value(file);
    if (proof.doubt == update::Doubt::Wrong) { giveUp(proof.reason); return; }
    if (proof.doubt != update::Doubt::None || !proof.covers(file, m_sha256))
    {
        // Maybe this program is only too old for how the new one is signed.
        m_givenUp.insert(m_version);
        stop(UpdateInfo::Status::Available);
        return;
    }
    const QDateTime since = std::max(proof.signedAt, m_release.publishedAt);
    if (!m_isWanted && since.msecsTo(m_release.askedAt) < m_parts.restMs) { stop(UpdateInfo::Status::Available); return; }

    joinAside();                                            // An old version may just be on its way out.
    const QString problem = m_parts.way->open(m_version, m_proof);
    if (!problem.isEmpty()) { stop(UpdateInfo::Status::InstallFailed, problem); return; }
    m_step = Step::File;
    UpdateWay& way = *m_parts.way;
    m_fetch.start(update::addressOf(file, m_version, m_parts.source), way.maxBytes(), *way.file(), m_parts.source, way.folder(), way.room());
}

void Updater::fileFetched(UpdateFetch::End end)
{
    switch (end)
    {
    case UpdateFetch::End::Done: break;
    case UpdateFetch::End::Unreachable:
        stop(UpdateInfo::Status::Available, m_isWanted ? u"The connection was lost. Try again later."_s : QString());
        return;
    case UpdateFetch::End::NoRoom: stop(UpdateInfo::Status::InstallFailed, u"There is not enough room on the disk."_s); return;
    case UpdateFetch::End::Missing: case UpdateFetch::End::Refused:
        m_givenUp.insert(m_version);
        stop(UpdateInfo::Status::InstallFailed, u"The release has no file that fits this PC."_s);
        return;
    }
    struct Outcome { QString problem; bool isWrong = false; };
    const auto outcome = std::make_shared<Outcome>();
    m_step = Step::Prepare;
    show(UpdateInfo::Status::Installing);
    runAside([this, outcome]() { outcome->problem = m_parts.way->prepare(m_version, m_sha256, m_stop, outcome->isWrong); }, [this, outcome]()
    {
        if (std::exchange(m_isUnwanted, false))
        {
            stop(UpdateInfo::Status::Available);
            m_parts.way->drop();
            checked();                                      // Maybe that is why.
            return;
        }
        if (outcome->isWrong) { giveUp(outcome->problem); return; }
        if (!outcome->problem.isEmpty())
        {
            m_troubles.tried = m_version;
            emit troubled(m_troubles);
            stop(UpdateInfo::Status::InstallFailed, outcome->problem);
            return;
        }
        m_step = Step::None;
        if (m_parts.way->isByItself()) { m_parts.way->close(); } // The other one still has to be handed over.
        m_info.latestVersion = m_version;
        show(UpdateInfo::Status::Ready);
    });
}

void Updater::finish(std::function<void()> then)
{
    if (ready().isEmpty() || !m_parts.way || m_step != Step::None) { return; }
    if (m_parts.way->isByItself() || m_isInstalled) { then(); return; }
    struct Outcome { QString problem; bool isCancelled = false; };
    const auto outcome = std::make_shared<Outcome>();
    m_step = Step::Finish;
    show(UpdateInfo::Status::Installing);
    runAside([this, outcome]() { outcome->problem = m_parts.way->finish(m_stop, outcome->isCancelled); }, [this, outcome, then = std::move(then)]()
    {
        m_step = Step::None;
        if (outcome->isCancelled) { show(UpdateInfo::Status::Ready); return; }
        if (!outcome->problem.isEmpty()) { stop(UpdateInfo::Status::InstallFailed, outcome->problem); return; }
        m_isInstalled = true;
        stop(UpdateInfo::Status::Ready);
        then();
    });
}

void Updater::tidyLater()
{
    if (!m_parts.way) { return; }
    QTimer::singleShot(TidyAfterMs, this, [this]()
    {
        if (m_step == Step::None && ready().isEmpty()) { runAside([this]() { m_parts.way->tidy(); }, []() {}); }
    });
}

} // namespace hub
