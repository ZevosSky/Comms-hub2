/**
 * @file Updater.h
 * @brief From "there is a new version" to "it runs from the next start on": when to fetch it, what to trust, and what to say.
 *
 * Nothing of the running version is touched, and nothing of the new one is used before it is proven to be built from the tag of just
 * this version (see update/Proof.h). What goes wrong is thrown away, and the release page is always left.
 */
#pragma once

#include "app/UpdateChecker.h"
#include "app/UpdateFetch.h"
#include "app/UpdateInstall.h"
#include "update/Proof.h"

#include <QBuffer>
#include <QObject>
#include <QSet>

#include <atomic>
#include <functional>
#include <memory>
#include <thread>

namespace hub
{

class Updater : public QObject
{
    Q_OBJECT

public:
    struct Parts                                            ///< Tests have their own. Not from an option or a setting, see update/Source.h.
    {
        update::Source source = update::Source::ours();
        QUrl endpoint;                                      ///< Empty: that of `source`.
        std::unique_ptr<UpdateWay> way;                     ///< Null: this copy can only point to the release page.
        std::function<update::Proof(const QByteArray&, const QString&)> readProof;
        std::function<void(std::function<void()>)> mayFetch; ///< Calls back when now is a good time, not in the middle of a call. Or never.
        qint64 restMs = 24 * 60 * 60 * 1000;                ///< So old a release has to be before it comes by itself: time to take it back.
        UpdateFetch::Limits limits;
    };
    static Parts ownParts(const QString& dataFolder);

    explicit Updater(Parts parts, QObject* parent = nullptr);
    ~Updater() override;                                    ///< Stops what runs, and waits for it.

    void check();
    void checkIfDue(qint64 everyMs);                        ///< See UpdateChecker.
    void setByItself(bool on);                              ///< The setting. Off: what is prepared does not come, unless the user has asked for it.
    bool canByItself() const { return m_parts.way && m_parts.way->isByItself(); }

    void install();                                         ///< The user wants the new version now, whatever the setting says.
    /** The version that a restart brings, or empty. */
    QString ready() const { return m_info.status == UpdateInfo::Status::Ready ? m_info.latestVersion : QString(); }
    /** Before that restart. `then` comes at once, or after the system has asked for a password, but not at all when that fails. */
    void finish(std::function<void()> then);

    const UpdateInfo& info() const { return m_info; }
    QUrl releasePage() const { return m_page; }
    void tidyLater();                                       ///< Old versions go. Only for the one copy that takes care of updates.

signals:
    void changed();

private:
    enum class Step { None, Proof, File, Prepare, Finish };

    void checked();
    void consider();                                        ///< Begins by itself if everything speaks for it.
    void begin();
    void proofFetched(UpdateFetch::End end);
    void fileFetched(UpdateFetch::End end);
    void stop(UpdateInfo::Status status, const QString& message = {});
    void show(UpdateInfo::Status status, const QString& message = {});
    bool canInstall(const QString& version) const;
    /** Runs `work` on a thread of its own and then `done` on this one, unless this object is gone by then. */
    void runAside(std::function<void()> work, std::function<void()> done);
    void joinAside();

    Parts m_parts;
    UpdateChecker m_checker;
    UpdateFetch m_fetch;
    UpdateInfo m_info;
    QUrl m_page;
    ReleaseAnswer m_release;                                ///< The last answer that names a newer version.
    QByteArray m_proof;
    QBuffer m_proofBuffer;
    QByteArray m_sha256;                                    ///< Of the file, as the proof says.
    QString m_version;                                      ///< The one that is being fetched and prepared.
    QSet<QString> m_givenUp;                                ///< No proof, or not the file of the proof: only the release page, until the next start.
    QSet<QString> m_tried;                                  ///< Could not be installed. Not once more by itself, but the user may.
    Step m_step = Step::None;
    bool m_byItself = true;
    bool m_isWanted = false;                                ///< The user has clicked "Install", so the setting and the hour do not matter.
    std::thread m_aside;
    std::atomic_bool m_stop = false;
};

} // namespace hub
