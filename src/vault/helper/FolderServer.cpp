/**
 * @file FolderServer.cpp
 * @brief See FolderServer.h. The messages are described in the kernel's include/uapi/linux/fuse.h.
 */
#include "vault/helper/FolderServer.h"

#include "vault/helper/HandOver.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <iterator>
#include <string_view>
#include <thread>
#include <type_traits>

#include <dirent.h>
#include <fcntl.h>
#include <linux/fuse.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

namespace hub
{

namespace
{

constexpr std::uint64_t RootNumber = FUSE_ROOT_ID;
constexpr std::uint64_t KeepSeconds = 3600;
constexpr std::size_t MostName = 255;
/** The message, what one write carries, and a little more: the kernel refuses to read into less than it may need. */
constexpr std::size_t MessageBytes = StoredFile::MostBytes + 8192;
/** On a hard disk a sync takes 10 ms and more, but several at once hardly take longer. */
constexpr int SyncThreads = 4;
// Whatever a program asks for: nobody else has any business here, and we have to be able to open everything again.
constexpr mode_t FileRights = 0600;
constexpr mode_t FolderRights = 0700;

/** For so long something waits for what was written before it. Mostly that takes less than one, and no program may hang because of it. */
constexpr std::chrono::milliseconds EarlierPatience(250);

/** Below that. Most of what a browser writes into one file is smaller, and more would only make others slower. */
constexpr std::uint64_t LittleRoom = 16 * 1024 * 1024;

int resultOf(int returned) { return returned == 0 ? 0 : -errno; }

/** `length` is that of the contents, if it is a file. */
fuse_attr attributesOf(const struct stat& now, std::uint64_t length)
{
    fuse_attr shown {};
    shown.ino = now.st_ino;
    shown.size = S_ISREG(now.st_mode) ? length : std::uint64_t(now.st_size);
    shown.blocks = std::uint64_t(now.st_blocks);
    shown.atime = std::uint64_t(now.st_atim.tv_sec);
    shown.mtime = std::uint64_t(now.st_mtim.tv_sec);
    shown.ctime = std::uint64_t(now.st_ctim.tv_sec);
    shown.atimensec = std::uint32_t(now.st_atim.tv_nsec);
    shown.mtimensec = std::uint32_t(now.st_mtim.tv_nsec);
    shown.ctimensec = std::uint32_t(now.st_ctim.tv_nsec);
    shown.mode = now.st_mode;
    shown.nlink = std::uint32_t(now.st_nlink);
    shown.uid = now.st_uid;
    shown.gid = now.st_gid;
    shown.blksize = std::uint32_t(FileCipher::UnitBytes);
    return shown;
}

} // namespace

struct FolderServer::Node
{
    std::uint64_t number = 0;
    NodePtr folder;                                         ///< Not set: the top.
    std::string name;
    std::uint64_t lookups = 0;                              ///< How often the kernel has been told of it.
    bool isGone = false;                                    ///< Deleted. Whoever has it open may go on.
    std::unique_ptr<StoredFile> file;                       ///< One for all who have it open.
    int opens = 0;
    /** Whoever has it open writes past the cache of the kernel, or did so last. The same for all at a time, or one would not see the other's. */
    bool isPastCache = false;
};

/** A message of the kernel. Everything in it is looked at before it is used. */
struct FolderServer::Request
{
    fuse_in_header head {};
    const std::uint8_t* body = nullptr;
    std::size_t bytes = 0;

    /** Null: the message is too short for that. */
    template <class T>
    const T* as() const { return bytes >= sizeof(T) ? reinterpret_cast<const T*>(body) : nullptr; }

    /** The name that begins at `at`, and where the next one would. Null: there is none that could be the name of a file. */
    const char* name(std::size_t at, std::size_t* next = nullptr) const
    {
        if (at >= bytes) { return nullptr; }
        const std::string_view rest(reinterpret_cast<const char*>(body + at), bytes - at);
        const std::size_t end = rest.find('\0');
        const std::string_view found = rest.substr(0, end);
        const bool isName = !found.empty() && found.size() <= MostName && found != "." && found != ".." && found.find('/') == std::string_view::npos;
        if (end == std::string_view::npos || !isName) { return nullptr; }
        if (next) { *next = at + end + 1; }
        return found.data();
    }
};

/** What goes back if there is no error, and the memory for it. */
struct FolderServer::Answer
{
    StoredFile::Space space;
    std::vector<std::uint8_t> list;
    alignas(std::uint64_t) std::uint8_t small[512];

    const void* body = nullptr;
    std::size_t bytes = 0;

    /** One of the kernel's structures, all zeros so far. */
    template <class T>
    T& say()
    {
        static_assert(sizeof(T) <= sizeof small && std::is_trivially_copyable_v<T>);
        body = small;
        bytes = sizeof(T);
        return *new (small) T {};
    }
};

struct FolderServer::Waiting
{
    std::chrono::steady_clock::time_point since;
    std::vector<std::uint8_t> message;
};

struct FolderServer::Sync
{
    std::uint64_t request;
    int file;                                               ///< A copy of the number, ours to close.
    bool dataOnly;
};

FolderServer::FolderServer(int folder, int device, MasterKeys keys, pid_t owner, const HandOver* handOver)
    : m_folder(folder), m_device(device), m_keys(std::move(keys)), m_owner(owner), m_user(::getuid()), m_handOver(handOver), m_lastNumber(RootNumber)
{
    auto top = std::make_shared<Node>();
    top->number = RootNumber;
    m_nodes.emplace(RootNumber, std::move(top));
}

FolderServer::~FolderServer()
{
    ::close(m_device);
    ::close(m_folder);
}

// ------------------------------------------------------------------------------------------------------------ messages

void FolderServer::send(std::uint64_t request, int error, const void* body, std::size_t bytes) const
{
    fuse_out_header head {};
    head.len = std::uint32_t(sizeof head + (error ? 0 : bytes));
    head.error = error;
    head.unique = request;
    const iovec parts[2] = { { &head, sizeof head }, { const_cast<void*>(body), bytes } };
    // If it fails, whoever had asked is gone, or the folder is. There is nobody to tell.
    [[maybe_unused]] const ssize_t sent = ::writev(m_device, parts, error || bytes == 0 ? 1 : 2);
}

bool FolderServer::greet()
{
    std::vector<std::uint8_t> message(MessageBytes);
    ssize_t got = 0;
    do { got = ::read(m_device, message.data(), message.size()); } while (got < 0 && (errno == EINTR || errno == EAGAIN));
    // A newer kernel sends more than is needed here, and an older one less than the structure has now.
    struct Hello
    {
        fuse_in_header head;
        std::uint32_t major;
        std::uint32_t minor;
        std::uint32_t readAhead;
        std::uint32_t flags;
    };
    Hello hello {};
    if (got < ssize_t(sizeof hello)) { return false; }
    std::memcpy(&hello, message.data(), sizeof hello);
    if (hello.head.opcode != FUSE_INIT) { return false; }
    // 7.23 came with the cache, in Linux 3.15.
    if (hello.major != FUSE_KERNEL_VERSION || hello.minor < 23 || !(hello.flags & FUSE_WRITEBACK_CACHE))
    {
        send(hello.head.unique, -EPROTO, nullptr, 0);
        return false;
    }
    fuse_init_out answer {};
    answer.major = FUSE_KERNEL_VERSION;
    answer.minor = std::min<std::uint32_t>(31, FUSE_KERNEL_MINOR_VERSION); // All that is used here. Later ones only add to it.
    answer.max_readahead = hello.readAhead;
    answer.flags = hello.flags & (FUSE_WRITEBACK_CACHE | FUSE_ASYNC_READ | FUSE_BIG_WRITES | FUSE_MAX_PAGES);
    answer.max_background = 16;
    answer.congestion_threshold = 12;
    answer.max_write = StoredFile::MostBytes;
    answer.max_pages = std::uint16_t(StoredFile::MostBytes / 4096);
    answer.time_gran = 1;
    send(hello.head.unique, 0, &answer, sizeof answer);
    return true;
}

void FolderServer::serve()
{
    std::vector<std::jthread> disk;                         // Before it goes, it does what is left.
    for (int i = 0; i < SyncThreads; ++i) { disk.emplace_back([this] { waitForDisk(); }); }
    std::vector<std::uint8_t> message(MessageBytes);
    Answer answer;
    ::fcntl(m_device, F_SETFL, ::fcntl(m_device, F_GETFL) | O_NONBLOCK);
    for (bool isQuiet = false;;)
    {
        if (isQuiet || !m_waiting.empty() || m_late > 0) { waitForMessage(answer); }
        const ssize_t got = ::read(m_device, message.data(), message.size());
        isQuiet = got < 0 && errno == EAGAIN;
        // ENOENT: whoever had asked has given up meanwhile.
        if (got < 0 && (errno == EINTR || errno == EAGAIN || errno == ENOENT)) { continue; }
        if (got <= 0) { break; }                            // ENODEV: it is over.
        ++m_answered;
        Request request;
        if (!readHead(message, std::size_t(got), request)) { continue; }
        if (hasToWait(request)) { m_waiting.push_back({ std::chrono::steady_clock::now(), { message.begin(), message.begin() + got } }); }
        else { handle(request, answer); }
    }
    const std::lock_guard lock(m_mutex);
    m_isOver = true;
    m_wake.notify_all();
}

bool FolderServer::readHead(const std::vector<std::uint8_t>& message, std::size_t bytes, Request& request)
{
    if (bytes < sizeof request.head) { return false; }
    std::memcpy(&request.head, message.data(), sizeof request.head);
    request.body = message.data() + sizeof request.head;
    request.bytes = bytes - sizeof request.head;
    return true;
}

bool FolderServer::hasToWait(const Request& request)
{
    const std::uint32_t what = request.head.opcode;
    return m_handOver && m_late == 0 && (what == FUSE_UNLINK || what == FUSE_RENAME || what == FUSE_RENAME2) && mayAsk(request) && m_handOver->ask();
}

void FolderServer::waitForMessage(Answer& answer)
{
    const auto goOn = [&]
    {
        Request request;
        if (readHead(m_waiting.front().message, m_waiting.front().message.size(), request)) { handle(request, answer); }
        m_waiting.pop_front();
    };
    for (;;)
    {
        int patience = -1;
        if (!m_waiting.empty())
        {
            const auto left = m_waiting.front().since + EarlierPatience - std::chrono::steady_clock::now();
            patience = std::max(0, int(std::chrono::ceil<std::chrono::milliseconds>(left).count()));
        }
        const bool isAsked = !m_waiting.empty() || m_late > 0;
        pollfd ready[] { { m_device, POLLIN, 0 }, { isAsked ? m_handOver->socket() : -1, POLLIN, 0 } };
        if (::poll(ready, std::size(ready), patience) < 0) { continue; }
        if (ready[1].revents)
        {
            int answered = m_handOver->answered();
            const bool isGone = answered == 0 && (ready[1].revents & (POLLHUP | POLLERR));
            if (isGone) { m_late = 0; }
            for (; answered > 0 && m_late > 0; --answered) { --m_late; }
            for (; !m_waiting.empty() && (answered > 0 || isGone); --answered) { goOn(); }
        }
        else if (patience == 0)
        {
            // Somebody has stopped it, or it has very much to do.
            m_late += int(m_waiting.size());
            while (!m_waiting.empty()) { goOn(); }
        }
        if (ready[0].revents) { return; }
    }
}

bool FolderServer::mayAsk(const Request& request) const
{
    // Signal 0 is none and only asks whether there is such a thread in that process. It works without /proc, which can be hidden.
    return request.head.uid == m_user && (::syscall(SYS_tgkill, m_owner, pid_t(request.head.pid), 0) == 0
                                          || (m_handOver && pid_t(request.head.pid) == m_handOver->process()));
}

void FolderServer::handle(const Request& request, Answer& answer)
{
    answer.body = nullptr;
    answer.bytes = 0;
    int error = 0;
    switch (request.head.opcode)
    {
    // Nobody waits for an answer to these.
    case FUSE_FORGET:
        if (const auto* const given = request.as<fuse_forget_in>()) { forget(request.head.nodeid, given->nlookup); }
        return;
    case FUSE_BATCH_FORGET:
        if (const auto* const given = request.as<fuse_batch_forget_in>())
        {
            const auto* const all = reinterpret_cast<const fuse_forget_one*>(given + 1);
            const std::size_t count = std::min<std::size_t>(given->count, (request.bytes - sizeof *given) / sizeof *all);
            for (std::size_t i = 0; i < count; ++i) { forget(all[i].nodeid, all[i].nlookup); }
        }
        return;
    case FUSE_INTERRUPT: return;                            // Everything ends soon by itself.

    // Only for our own process.
    case FUSE_LOOKUP: error = mayAsk(request) ? lookUp(request, answer) : -EACCES; break;
    case FUSE_OPEN: error = mayAsk(request) ? open(request, answer) : -EACCES; break;
    case FUSE_CREATE: error = mayAsk(request) ? create(request, answer) : -EACCES; break;
    case FUSE_OPENDIR: error = mayAsk(request) ? openFolder(request, answer) : -EACCES; break;
    case FUSE_MKDIR: error = mayAsk(request) ? makeFolder(request, answer) : -EACCES; break;
    case FUSE_UNLINK: error = mayAsk(request) ? remove(request, false) : -EACCES; break;
    case FUSE_RMDIR: error = mayAsk(request) ? remove(request, true) : -EACCES; break;
    case FUSE_RENAME: error = mayAsk(request) ? rename(request, false) : -EACCES; break;
    case FUSE_RENAME2: error = mayAsk(request) ? rename(request, true) : -EACCES; break;
    case FUSE_SETATTR: error = setAttributes(request, answer); break; // Looks for itself.

    // For whoever has got something from our process, and for the kernel itself.
    case FUSE_GETATTR: error = getAttributes(request, answer); break;
    case FUSE_READ: error = read(request, answer); break;
    case FUSE_WRITE: error = write(request, answer); break;
    case FUSE_READDIR: error = readFolder(request, answer); break;
    case FUSE_RELEASE: error = release(request); break;
    case FUSE_RELEASEDIR: error = releaseFolder(request); break;
    case FUSE_STATFS: error = room(answer); break;
    case FUSE_FSYNC:
    case FUSE_FSYNCDIR:
        error = sync(request, request.head.opcode == FUSE_FSYNCDIR);
        if (error == 0) { return; }                         // Another thread answers.
        break;
    default: error = -ENOSYS; break;                        // The kernel then does without, or tells the program.
    }
    send(request.head.unique, error, answer.body, answer.bytes);
}

// --------------------------------------------------------------------------------------------------------------- names

FolderServer::NodePtr FolderServer::find(std::uint64_t id) const
{
    const auto found = m_nodes.find(id);
    return found == m_nodes.end() ? nullptr : found->second;
}

std::string FolderServer::pathOf(const Node& node) const
{
    if (!node.folder) { return "."; }
    std::string path = node.name;
    for (const Node* above = node.folder.get(); above->folder; above = above->folder.get()) { path = above->name + '/' + path; }
    return path;
}

std::string FolderServer::pathOf(const Node& folder, const char* name) const
{
    return folder.folder ? pathOf(folder) + '/' + name : std::string(name);
}

/** What the kernel is told of a file or folder. `file`: the same one, if it is open anyway. */
int FolderServer::look(const char* path, const StoredFile* file, fuse_attr& shown) const
{
    struct stat now {};
    if ((file ? ::fstat(file->number(), &now) : ::fstatat(m_folder, path, &now, AT_SYMLINK_NOFOLLOW)) != 0) { return -errno; }
    std::uint64_t length = 0;
    if (S_ISREG(now.st_mode)) { length = file ? std::uint64_t(std::max<std::int64_t>(file->length(), 0)) : StoredFile::lengthOf(m_folder, path, now); }
    shown = attributesOf(now, length);
    return 0;
}

/** Tells the kernel of what is there under this name. */
int FolderServer::enter(const NodePtr& folder, const char* name, void* entry, NodePtr* found)
{
    auto& shown = *static_cast<fuse_entry_out*>(entry);
    if (const int error = look(pathOf(*folder, name).c_str(), nullptr, shown.attr); error != 0) { return error; }
    const mode_t kind = mode_t(shown.attr.mode);
    if (!S_ISREG(kind) && !S_ISDIR(kind)) { return -EACCES; } // Not from us.

    const auto [place, isNew] = m_names.try_emplace({ folder->number, name }, m_lastNumber + 1);
    if (isNew)
    {
        auto node = std::make_shared<Node>();
        node->number = ++m_lastNumber;
        node->folder = folder;
        node->name = name;
        m_nodes.emplace(node->number, std::move(node));
    }
    const NodePtr& node = m_nodes.at(place->second);
    ++node->lookups;
    shown.nodeid = node->number;
    shown.entry_valid = KeepSeconds;
    shown.attr_valid = KeepSeconds;
    if (found) { *found = node; }
    return 0;
}

/** Nothing has this name any more. */
void FolderServer::leave(const Node& folder, const char* name)
{
    const auto place = m_names.find({ folder.number, name });
    if (place == m_names.end()) { return; }
    m_nodes.at(place->second)->isGone = true;
    m_names.erase(place);
}

void FolderServer::forget(std::uint64_t id, std::uint64_t count)
{
    const auto found = m_nodes.find(id);
    if (found == m_nodes.end() || id == RootNumber) { return; }
    Node& node = *found->second;
    node.lookups -= std::min(count, node.lookups);
    if (node.lookups > 0) { return; }
    if (!node.isGone) { m_names.erase({ node.folder->number, node.name }); }
    m_writtenIn.erase(id);
    m_nodes.erase(found);
}

int FolderServer::lookUp(const Request& request, Answer& answer)
{
    const char* const name = request.name(0);
    if (!name) { return -EINVAL; }
    const NodePtr folder = find(request.head.nodeid);
    if (!folder) { return -ESTALE; }
    auto& entry = answer.say<fuse_entry_out>();
    const int error = enter(folder, name, &entry, nullptr);
    if (error != -ENOENT) { return error; }
    entry.entry_valid = KeepSeconds;                        // The kernel remembers that there is nothing.
    return 0;
}

int FolderServer::remove(const Request& request, bool isFolder)
{
    const char* const name = request.name(0);
    if (!name) { return -EINVAL; }
    const NodePtr folder = find(request.head.nodeid);
    if (!folder) { return -ESTALE; }
    const int error = resultOf(::unlinkat(m_folder, pathOf(*folder, name).c_str(), isFolder ? AT_REMOVEDIR : 0));
    if (error == 0) { leave(*folder, name); }
    return error;
}

int FolderServer::rename(const Request& request, bool withFlags)
{
    std::uint64_t target = 0;
    unsigned flags = 0;
    std::size_t at = 0;
    if (const auto* const given = request.as<fuse_rename2_in>(); withFlags && given)
    {
        target = given->newdir;
        flags = given->flags;
        at = sizeof *given;
    }
    else if (const auto* const older = request.as<fuse_rename_in>(); !withFlags && older)
    {
        target = older->newdir;
        at = sizeof *older;
    }
    else { return -EINVAL; }
    std::size_t next = 0;
    const char* const name = request.name(at, &next);
    const char* const newName = name ? request.name(next) : nullptr;
    constexpr unsigned NotOver = 1;                         // RENAME_NOREPLACE, the only one that anybody uses.
    if (!newName || (flags & ~NotOver)) { return -EINVAL; }
    const NodePtr from = find(request.head.nodeid);
    const NodePtr to = find(target);
    if (!from || !to) { return -ESTALE; }

    const std::string old = pathOf(*from, name);
    const std::string path = pathOf(*to, newName);
    if (::syscall(SYS_renameat2, m_folder, old.c_str(), m_folder, path.c_str(), flags) != 0) { return -errno; }
    if (from == to && std::string_view(name) == newName) { return 0; }
    leave(*to, newName);
    const auto place = m_names.find({ from->number, name });
    if (place == m_names.end()) { return 0; }
    const NodePtr node = m_nodes.at(place->second);
    m_names.erase(place);
    m_names[{ to->number, newName }] = node->number;
    node->folder = to;
    node->name = newName;
    return 0;
}

// --------------------------------------------------------------------------------------------------------- attributes

int FolderServer::getAttributes(const Request& request, Answer& answer)
{
    const NodePtr node = find(request.head.nodeid);
    if (!node || (node->isGone && !node->file)) { return -ESTALE; } // Something else may have got its name.
    auto& shown = answer.say<fuse_attr_out>();
    shown.attr_valid = KeepSeconds;
    return look(pathOf(*node).c_str(), node->file.get(), shown.attr);
}

int FolderServer::setAttributes(const Request& request, Answer& answer)
{
    const auto* const given = request.as<fuse_setattr_in>();
    if (!given) { return -EINVAL; }
    // Two more may do this: whoever has the file open, a page process with a file of its own for example, and the kernel, which
    // hands in later when a file was changed. It does that as nobody's process, and nobody else can reach us as another user.
    constexpr std::uint32_t Times = FATTR_ATIME | FATTR_MTIME | FATTR_CTIME | FATTR_ATIME_NOW | FATTR_MTIME_NOW;
    const bool isKernel = request.head.uid != m_user && !(given->valid & ~(Times | FATTR_FH));
    if (!isKernel && !(given->valid & FATTR_FH) && !mayAsk(request)) { return -EACCES; }
    if (given->valid & (FATTR_UID | FATTR_GID)) { return -EPERM; }

    const NodePtr node = find(request.head.nodeid);
    if (!node || (node->isGone && !node->file)) { return -ESTALE; }
    const std::string path = pathOf(*node);
    std::unique_ptr<StoredFile> brief;
    if ((given->valid & FATTR_SIZE) && !node->file)
    {
        if (const int error = StoredFile::open(m_folder, path.c_str(), m_keys, brief); error != 0) { return error; }
    }
    StoredFile* const file = node->file ? node->file.get() : brief.get();
    if (given->valid & FATTR_SIZE)
    {
        if (const int error = file->setLength(given->size); error != 0) { return error; }
    }
    if (given->valid & (FATTR_ATIME | FATTR_MTIME))
    {
        const auto time = [&](std::uint32_t set, std::uint32_t isNow, std::uint64_t seconds, std::uint32_t nanoseconds) -> timespec
        {
            if (!(given->valid & set)) { return { 0, UTIME_OMIT }; }
            if (given->valid & isNow) { return { 0, UTIME_NOW }; }
            return { time_t(seconds), long(nanoseconds) };
        };
        const timespec times[2] = { time(FATTR_ATIME, FATTR_ATIME_NOW, given->atime, given->atimensec), time(FATTR_MTIME, FATTR_MTIME_NOW, given->mtime, given->mtimensec) };
        if ((file ? ::futimens(file->number(), times) : ::utimensat(m_folder, path.c_str(), times, AT_SYMLINK_NOFOLLOW)) != 0) { return -errno; }
    }
    // Rights stay as they are, see FileRights. That is no error.
    auto& shown = answer.say<fuse_attr_out>();
    shown.attr_valid = KeepSeconds;
    return look(path.c_str(), file, shown.attr);
}

int FolderServer::room(Answer& answer) const
{
    struct statvfs now {};
    if (::fstatvfs(m_folder, &now) != 0) { return -errno; }
    fuse_kstatfs& shown = answer.say<fuse_statfs_out>().st;
    shown.blocks = now.f_blocks;
    shown.bfree = now.f_bfree;
    shown.bavail = now.f_bavail;
    shown.files = now.f_files;
    shown.ffree = now.f_ffree;
    shown.bsize = std::uint32_t(now.f_bsize);
    shown.frsize = std::uint32_t(now.f_frsize);
    shown.namelen = std::uint32_t(MostName);
    return 0;
}

// --------------------------------------------------------------------------------------------------------------- files

bool FolderServer::hasLittleRoom() const
{
    struct statvfs now {};
    return ::fstatvfs(m_folder, &now) == 0 && std::uint64_t(now.f_bavail) * now.f_frsize < LittleRoom;
}

std::uint32_t FolderServer::isOpened(Node& node, std::uint32_t flags)
{
    const bool isToWrite = (flags & O_ACCMODE) != O_RDONLY;
    std::uint32_t answer = node.isPastCache ? FOPEN_DIRECT_IO : FOPEN_KEEP_CACHE; // Nobody else has changed it.
    if (node.opens == 0)
    {
        const bool wasPastCache = std::exchange(node.isPastCache, isToWrite && hasLittleRoom());
        answer = node.isPastCache ? FOPEN_DIRECT_IO : wasPastCache ? 0 : FOPEN_KEEP_CACHE;
    }
    ++node.opens;
    ++m_open;
    if (m_handOver && isToWrite && !node.isGone && !m_writtenIn.contains(node.folder->number))
    {
        if (m_handOver->watch(pathOf(*node.folder))) { m_writtenIn.insert(node.folder->number); }
    }
    return answer;
}

int FolderServer::open(const Request& request, Answer& answer)
{
    const NodePtr node = find(request.head.nodeid);
    if (!node || (node->isGone && !node->file)) { return -ESTALE; }
    if (!node->file)
    {
        if (const int error = StoredFile::open(m_folder, pathOf(*node).c_str(), m_keys, node->file); error != 0) { return error; }
    }
    const auto* const given = request.as<fuse_open_in>();
    answer.say<fuse_open_out>().open_flags = isOpened(*node, given ? given->flags : 0);
    return 0;
}

int FolderServer::create(const Request& request, Answer& answer)
{
    struct Both
    {
        fuse_entry_out entry;
        fuse_open_out open;
    };
    const auto* const given = request.as<fuse_create_in>();
    const char* const name = given ? request.name(sizeof *given) : nullptr;
    if (!name) { return -EINVAL; }
    const NodePtr folder = find(request.head.nodeid);
    if (!folder) { return -ESTALE; }
    const std::string path = pathOf(*folder, name);
    const int made = ::openat(m_folder, path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | int(given->flags & O_EXCL), FileRights);
    if (made < 0) { return -errno; }
    ::close(made);
    std::unique_ptr<StoredFile> file;
    if (const int error = StoredFile::open(m_folder, path.c_str(), m_keys, file); error != 0) { return error; }
    auto& both = answer.say<Both>();
    NodePtr node;
    if (const int error = enter(folder, name, &both.entry, &node); error != 0) { return error; }
    if (!node->file) { node->file = std::move(file); }
    both.open.open_flags = isOpened(*node, given->flags);
    return 0;
}

int FolderServer::release(const Request& request)
{
    const NodePtr node = find(request.head.nodeid);
    if (!node || node->opens == 0) { return 0; }
    if (--node->opens == 0 && !node->file->isShort()) { node->file.reset(); }
    --m_open;
    return 0;
}

int FolderServer::read(const Request& request, Answer& answer)
{
    const auto* const given = request.as<fuse_read_in>();
    if (!given) { return -EINVAL; }
    const NodePtr node = find(request.head.nodeid);
    if (!node || !node->file) { return -EBADF; }
    const std::uint8_t* found = nullptr;
    const ssize_t got = node->file->read(given->offset, given->size, answer.space, found);
    if (got < 0) { return int(got); }
    answer.body = found;
    answer.bytes = std::size_t(got);
    return 0;
}

int FolderServer::write(const Request& request, Answer& answer)
{
    const auto* const given = request.as<fuse_write_in>();
    if (!given || given->size > request.bytes - sizeof *given) { return -EINVAL; }
    const NodePtr node = find(request.head.nodeid);
    if (!node || !node->file) { return -EBADF; }
    // Past the cache whoever writes hears of an error, and goes on where the file ended before. Half of what was refused would lie behind that.
    const std::int64_t before = node->isPastCache && !node->file->isShort() ? node->file->length() : -1;
    const int error = node->file->write(given->offset, reinterpret_cast<const std::uint8_t*>(given + 1), given->size, answer.space);
    if (error != 0 && before >= 0) { node->file->setLength(std::uint64_t(before)); }
    answer.say<fuse_write_out>().size = given->size;
    return error;
}

/** 0: a thread is on its way to the disk and answers. */
int FolderServer::sync(const Request& request, bool isFolder)
{
    const auto* const given = request.as<fuse_fsync_in>();
    if (!given) { return -EINVAL; }
    const NodePtr node = find(request.head.nodeid);
    if (!node || (isFolder ? node->isGone : !node->file)) { return -EBADF; }
    const int file = isFolder ? ::openat(m_folder, pathOf(*node).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC) : ::fcntl(node->file->number(), F_DUPFD_CLOEXEC, 0);
    if (file < 0) { return -errno; }
    const std::lock_guard lock(m_mutex);
    m_syncs.push({ request.head.unique, file, (given->fsync_flags & FUSE_FSYNC_FDATASYNC) != 0 });
    m_wake.notify_one();
    return 0;
}

void FolderServer::waitForDisk()
{
    std::unique_lock lock(m_mutex);
    for (;;)
    {
        m_wake.wait(lock, [this] { return m_isOver || !m_syncs.empty(); });
        if (m_syncs.empty()) { return; }
        const Sync next = m_syncs.front();
        m_syncs.pop();
        lock.unlock();
        const int error = resultOf(next.dataOnly ? ::fdatasync(next.file) : ::fsync(next.file));
        ::close(next.file);
        send(next.request, error, nullptr, 0);
        lock.lock();
    }
}

// ------------------------------------------------------------------------------------------------------------- folders

int FolderServer::makeFolder(const Request& request, Answer& answer)
{
    const auto* const given = request.as<fuse_mkdir_in>();
    const char* const name = given ? request.name(sizeof *given) : nullptr;
    if (!name) { return -EINVAL; }
    const NodePtr folder = find(request.head.nodeid);
    if (!folder) { return -ESTALE; }
    if (::mkdirat(m_folder, pathOf(*folder, name).c_str(), FolderRights) != 0) { return -errno; }
    return enter(folder, name, &answer.say<fuse_entry_out>(), nullptr);
}

int FolderServer::openFolder(const Request& request, Answer& answer)
{
    const NodePtr node = find(request.head.nodeid);
    if (!node || node->isGone) { return -ESTALE; }
    const int number = ::openat(m_folder, pathOf(*node).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (number < 0) { return -errno; }
    DIR* const folder = ::fdopendir(number);
    if (!folder)
    {
        const int error = -errno;
        ::close(number);
        return error;
    }
    // The whole list now, so that it does not matter what happens to the folder while somebody goes through it.
    std::vector<Listed> all;
    errno = 0;
    while (const dirent* const entry = ::readdir(folder)) { all.push_back({ entry->d_name, entry->d_ino, entry->d_type }); }
    const int error = -errno;
    ::closedir(folder);
    if (error != 0) { return error; }
    answer.say<fuse_open_out>().fh = ++m_lastNumber;
    m_listings.emplace(m_lastNumber, std::move(all));
    return 0;
}

int FolderServer::readFolder(const Request& request, Answer& answer)
{
    const auto* const given = request.as<fuse_read_in>();
    if (!given) { return -EINVAL; }
    const auto listing = m_listings.find(given->fh);
    if (listing == m_listings.end()) { return -EBADF; }
    const std::size_t most = std::min<std::size_t>(given->size, StoredFile::MostBytes);
    answer.list.clear();
    for (std::uint64_t i = given->offset; i < listing->second.size(); ++i)
    {
        const Listed& one = listing->second[std::size_t(i)];
        const std::size_t at = answer.list.size();
        const std::size_t size = FUSE_DIRENT_ALIGN(FUSE_NAME_OFFSET + one.name.size());
        if (at + size > most) { break; }
        fuse_dirent entry {};
        entry.ino = one.number;
        entry.off = i + 1;
        entry.namelen = std::uint32_t(one.name.size());
        entry.type = one.type;
        answer.list.resize(at + size);
        std::memcpy(answer.list.data() + at, &entry, FUSE_NAME_OFFSET);
        std::memcpy(answer.list.data() + at + FUSE_NAME_OFFSET, one.name.data(), one.name.size());
    }
    answer.body = answer.list.data();
    answer.bytes = answer.list.size();
    return 0;
}

int FolderServer::releaseFolder(const Request& request)
{
    const auto* const given = request.as<fuse_release_in>();
    if (!given) { return -EINVAL; }
    m_listings.erase(given->fh);
    return 0;
}

} // namespace hub
