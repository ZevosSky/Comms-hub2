/**
 * @file FolderServer.h
 * @brief Shows the encrypted folder in the clear, to one process only. Speaks the kernel's own protocol (/dev/fuse), without a library.
 *
 * WHO MAY LOOK: threads of the process that has started us. Whatever begins with a name or opens something asks for that; what goes on
 * with a file that is open does not, because its number can only come from that process: it gives some to its page processes. How
 * long a file is and how old, anybody may know who knows its name, for the encrypted file says the same.
 *
 * WRITES GO THROUGH THE KERNEL'S CACHE (FUSE_WRITEBACK_CACHE). Without it a write takes long enough for a kill to hit the middle of it, and
 * LevelDB would find half a record, call its database damaged, and the browser would throw it away. HandOver.h says how it soon gets to us
 * nevertheless.
 *
 * NOT WITH LITTLE ROOM ON THE DISK. What the kernel has accepted can then find none later on, and all that is left is an error as the file is
 * closed. The browser takes no notice of that one: it puts the empty file in the place of the old one. So whoever opens a file to write then
 * does without the cache, and hears of it from the write itself, as on the disk. The old file stays. Such a file cannot be mapped into the
 * memory of a program: the browser then has its cache for graphics in memory only, until the next start.
 *
 * ONE THING AFTER THE OTHER. The kernel hands in the parts of a file in their order, and that way they reach the system. Several threads
 * would write a later part before an earlier one, and if we were killed just then, there would be a hole in the file. Only a sync
 * waits for the disk, so those have threads of their own. By then everything it is about has been written.
 *
 * Nor may the kernel hand in later what was written before something is renamed or deleted, see HandOver.h. Meanwhile we go on answering,
 * for what it hands in comes to us.
 *
 * Nobody else writes in the folder as long as we serve it, so the kernel may remember all that it has been told.
 */
#pragma once

#include "vault/helper/StoredFile.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <queue>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <sys/types.h>

struct fuse_attr;

namespace hub
{

class HandOver;

class FolderServer
{
public:
    /** `folder` is an open handle of the encrypted folder, `device` what fusermount3 has given us. Both are ours from now on. `owner`: the
     *  process that may look. `handOver` may as well, and hears of each folder where somebody opens a file to write. */
    FolderServer(int folder, int device, MasterKeys keys, pid_t owner, const HandOver* handOver = nullptr);
    ~FolderServer();
    FolderServer(const FolderServer&) = delete;
    FolderServer& operator=(const FolderServer&) = delete;

    /** Answers the first message of the kernel. False: it is too old, and nothing may be served. */
    bool greet();
    /** Answers until the folder has been taken away and the last file in it is closed. */
    void serve();
    const MasterKeys& keys() const { return m_keys; }       ///< Never change.
    /** Changes with every message. For any thread. */
    unsigned answered() const { return m_answered; }
    /** For any thread. */
    bool hasOpenFiles() const { return m_open > 0; }

private:
    struct Node;
    struct Request;
    struct Answer;
    struct Sync;
    struct Waiting;
    struct Listed
    {
        std::string name;
        std::uint64_t number;
        unsigned type;
    };
    using NodePtr = std::shared_ptr<Node>;

    bool mayAsk(const Request& request) const;
    void handle(const Request& request, Answer& answer);
    static bool readHead(const std::vector<std::uint8_t>& message, std::size_t bytes, Request& request);
    bool hasToWait(const Request& request);
    /** Until there is one to read. Meanwhile it goes on with those that had to wait. */
    void waitForMessage(Answer& answer);
    void send(std::uint64_t request, int error, const void* body, std::size_t bytes) const;
    void waitForDisk();

    NodePtr find(std::uint64_t id) const;
    std::string pathOf(const Node& node) const;
    std::string pathOf(const Node& folder, const char* name) const;
    int look(const char* path, const StoredFile* file, fuse_attr& shown) const;
    int enter(const NodePtr& folder, const char* name, void* entry, NodePtr* found);
    void leave(const Node& folder, const char* name);
    void forget(std::uint64_t id, std::uint64_t count);
    /** Returns what the kernel is to know of it. `flags`: how it was asked for. */
    std::uint32_t isOpened(Node& node, std::uint32_t flags);
    bool hasLittleRoom() const;

    int lookUp(const Request& request, Answer& answer);
    int getAttributes(const Request& request, Answer& answer);
    int setAttributes(const Request& request, Answer& answer);
    int open(const Request& request, Answer& answer);
    int create(const Request& request, Answer& answer);
    int release(const Request& request);
    int read(const Request& request, Answer& answer);
    int write(const Request& request, Answer& answer);
    int sync(const Request& request, bool isFolder);
    int openFolder(const Request& request, Answer& answer);
    int readFolder(const Request& request, Answer& answer);
    int releaseFolder(const Request& request);
    int makeFolder(const Request& request, Answer& answer);
    int remove(const Request& request, bool isFolder);
    int rename(const Request& request, bool withFlags);
    int room(Answer& answer) const;

    const int m_folder;
    const int m_device;
    const MasterKeys m_keys;
    const pid_t m_owner;
    const uid_t m_user;
    const HandOver* const m_handOver;

    std::map<std::uint64_t, NodePtr> m_nodes;               ///< What the kernel knows, by the number we have given it.
    std::map<std::pair<std::uint64_t, std::string>, std::uint64_t> m_names; ///< By folder and name.
    std::map<std::uint64_t, std::vector<Listed>> m_listings;
    std::uint64_t m_lastNumber;
    std::set<std::uint64_t> m_writtenIn;                    ///< Folders that m_handOver knows of.
    std::deque<Waiting> m_waiting;                          ///< Messages for which m_handOver has been asked.
    int m_late = 0;                                         ///< Answers of m_handOver that nobody waits for any more.

    std::mutex m_mutex;                                     ///< For the syncs.
    std::condition_variable m_wake;
    std::queue<Sync> m_syncs;
    bool m_isOver = false;
    std::atomic<unsigned> m_answered = 0;
    std::atomic<int> m_open = 0;
};

} // namespace hub
