"""What every part of the power-cut test needs: the practice disk with a file system on it, mounted and unmounted in the ordinary way.

Everything happens in a mount space of its own (see run.sh), on files that lie in memory. Nothing is stopped, frozen or taken away by force:
a file system is unmounted first, then its loop device let go, then the practice disk unmounted.
"""
import fcntl
import os
import socket
import struct
import subprocess
import time

WORK = os.environ.get("POWERCUT_WORK", "/dev/shm/powercut")     # Images and records
HOME = os.environ.get("POWERCUT_HOME", "/srv/powercut")         # Programs and the places to mount at
USER = os.environ.get("POWERCUT_USER") or os.environ.get("SUDO_USER", "nobody")  # The browser does not run as root
LIBRARIES = os.environ.get("POWERCUT_LIBRARIES", "")        # Where the programs find theirs, if not in the usual places
BIN = HOME + "/bin"
PRACTICE = HOME + "/pd"
DISK = HOME + "/disk"
MARKS = PRACTICE + "/marks"


def run(*command, **more):
    return subprocess.run([str(one) for one in command], check=True, capture_output=True, text=True, **more).stdout


def prepare_system(kind):
    """In the mount and network space of our own: nothing gets out, the plain kind finds no fusermount3, /var/tmp is empty."""
    lo = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    name = struct.pack("16sh", b"lo", 0)
    flags = struct.unpack("16sh", fcntl.ioctl(lo, 0x8913, name))[1]
    fcntl.ioctl(lo, 0x8914, struct.pack("16sh", b"lo", flags | 1))
    run("mount", "-t", "tmpfs", "-o", "size=16m,mode=1777", "tmpfs", "/var/tmp")
    given = os.environ.get("POWERCUT_FUSERMOUNT")
    if kind != "plain" and given:
        run("mount", "-t", "overlay", "overlay", "-o", f"lowerdir={given}:/usr/bin", "/usr/bin")
    if kind == "plain" and os.path.exists("/usr/bin/fusermount3"):
        run("mount", "--bind", "/dev/null", "/usr/bin/fusermount3")


def unmount(place):
    """As anybody does it. Somebody may still be closing a file there."""
    for attempt in range(100):
        done = subprocess.run(["umount", place], capture_output=True, text=True)
        if done.returncode == 0:
            return
        time.sleep(0.1)
    raise RuntimeError(f"{place} could not be unmounted: {done.stderr}")


class PracticeDisk:
    """with PracticeDisk(image, record): the file system of a copy of the image is at DISK, and whatever happens to it gets into the record."""

    def __init__(self, image, record, options="", flush_ms=4):
        self.given = image, record, options, flush_ms

    def __enter__(self):
        image, record, options, flush_ms = self.given
        self.process = subprocess.Popen([BIN + "/practice_disk", PRACTICE, image, record, str(flush_ms)], stdout=subprocess.DEVNULL)
        self.loop = None
        self.is_mounted = False
        try:
            for _ in range(100):
                if os.path.exists(PRACTICE + "/disk"):
                    break
                time.sleep(0.05)
            self.loop = run("losetup", "-f", "--show", PRACTICE + "/disk").strip()
            run("mount", "-t", "ext4", "-o", "errors=remount-ro" + options, self.loop, DISK)
            self.is_mounted = True
        except BaseException:
            self.__exit__()
            raise
        return self

    def mark(self, text):
        with open(MARKS, "wb", buffering=0) as file:
            file.write(text.encode() + b"\n")

    def __exit__(self, *_):
        if self.is_mounted:
            unmount(DISK)
        if self.loop:
            run("losetup", "-d", self.loop)
        unmount(PRACTICE)
        self.process.wait(30)


class Copy:
    """with Copy(image): a file system on an ordinary image, at DISK."""

    def __init__(self, image):
        self.image = image

    def __enter__(self):
        run("mount", "-t", "ext4", "-o", "loop,errors=remount-ro", self.image, DISK)
        return self

    def __exit__(self, *_):
        unmount(DISK)


def new_image(path, megabytes=600):
    with open(path, "wb") as file:
        file.truncate(megabytes * 1024 * 1024)
    run("mkfs.ext4", "-q", "-F", "-m", "0", "-E", "lazy_itable_init=0,lazy_journal_init=0", path)
    with Copy(path):
        run("chown", USER, DISK)
        run("chmod", "700", DISK)


def finish_image(image, record, result):
    """The disk as it was at the end of a record, after the ordinary unmounting: where the next one begins."""
    run(BIN + "/cut", "make", image, record, result, 10 ** 12, "all", 1)


class Record:
    """What Record.h describes. `marks`: [(event, seconds, text)]. `open[i]`: how many bytes no flush has covered just before event i."""

    HEAD = struct.Struct("=IIQQQQ")
    WRITE, ZEROS, FLUSH, MARK = 1, 2, 3, 4

    def __init__(self, path):
        self.marks = []
        self.open = []
        self.written = self.flushes = 0
        sizes = []                                          # Bytes written up to each event
        total = sure = 0
        with open(path, "rb") as file:
            while len(head := file.read(self.HEAD.size)) == self.HEAD.size:
                kind, size, _, length, covers, nanoseconds = self.HEAD.unpack(head)
                self.open.append(total - sure)
                sizes.append(total)
                if kind == self.MARK:
                    self.marks.append((len(sizes) - 1, nanoseconds / 1e9, file.read(size).decode().strip()))
                    continue
                file.seek(size, 1)
                if kind == self.FLUSH:
                    self.flushes += 1
                    sure = max(sure, sizes[covers] if covers < len(sizes) else total)
                else:
                    total += length
                    self.written += length if kind == self.WRITE else 0
        self.open.append(total - sure)
        self.seconds = nanoseconds / 1e9

    def __len__(self):
        return len(self.open) - 1

    def between(self, first, end, share, in_a_gap):
        """An event from `first` up to `end`. in_a_gap: one where something is open that no flush has covered, if there is one."""
        if in_a_gap:
            gaps = [i for i in range(first, end) if self.open[i]]
            if gaps:
                return gaps[int(share * len(gaps))]
            return None
        return first + int(share * (end - first))


def as_user(*command, env=(), **more):
    clean = {"PATH": "/usr/local/bin:/usr/bin:/bin", "LC_ALL": "C.UTF-8", **dict(env)}
    if LIBRARIES:
        clean["LD_LIBRARY_PATH"] = LIBRARIES
    return subprocess.Popen(["setpriv", "--reuid", USER, "--regid", USER, "--init-groups", *[str(one) for one in command]], env=clean, **more)
