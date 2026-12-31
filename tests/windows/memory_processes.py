#!/usr/bin/env python3
"""What tests/windows/memory.py asks Windows for: which processes belong to a program, what they hold, its window, keys and the screen."""
import collections
import contextlib
import ctypes
import mmap
import os
import re
import subprocess
import time
from array import array
from ctypes import wintypes

MB = 1024 * 1024
PAGE = 4096

# Libraries that can put a picture together. Which of them a process has loaded says what it draws with.
DRAWERS = re.compile(r"(?i)^(?:d3d9|d3d10warp|d3d11|d3d12|d3d12core|dcomp|opengl32|opengl32sw|libglesv2|vulkan-1|vk_swiftshader|nvwgf2umx|nvoglv64|atidxx64|amdxx64|igd\w+)\.dll$")
SWITCHES = re.compile(r"--(?:disable-gpu(?:-compositing)?(?=\s|$)|use-(?:gl|angle)=\S+|disable-software-rasterizer)")

QUERY_LIMITED, QUERY, READ, TERMINATE, SYNCHRONIZE = 0x1000, 0x400, 0x10, 0x1, 0x100000
MEM_COMMIT, MEM_MAPPED, MEM_IMAGE = 0x1000, 0x40000, 0x1000000
HIGHEST = 0x7FFFFFFE0000                                    # Nothing of a program lies above.
KEY_UP, ALT, CONTROL, WM_CLOSE = 0x2, 0x12, 0x11, 0x10

kernel = ctypes.WinDLL("kernel32", use_last_error=True)
psapi = ctypes.WinDLL("psapi", use_last_error=True)
user = ctypes.WinDLL("user32", use_last_error=True)
advapi = ctypes.WinDLL("advapi32", use_last_error=True)
ntdll = ctypes.WinDLL("ntdll")


class ProcessEntry(ctypes.Structure):
    _fields_ = [("size", wintypes.DWORD), ("usage", wintypes.DWORD), ("id", wintypes.DWORD), ("heap", ctypes.c_size_t),
                ("module", wintypes.DWORD), ("threads", wintypes.DWORD), ("parent", wintypes.DWORD), ("priority", wintypes.LONG),
                ("flags", wintypes.DWORD), ("file", wintypes.WCHAR * 260)]


class Counters(ctypes.Structure):
    """PROCESS_MEMORY_COUNTERS_EX2, which Windows knows since the end of 2023."""
    _fields_ = [("size", wintypes.DWORD), ("faults", wintypes.DWORD)] + [(name, ctypes.c_size_t) for name in (
        "peak_working_set", "working_set", "peak_paged_pool", "paged_pool", "peak_nonpaged_pool", "nonpaged_pool", "pagefile", "peak_pagefile",
        "commit", "private")] + [("shared_commit", ctypes.c_uint64)]


class Region(ctypes.Structure):
    _fields_ = [("base", ctypes.c_uint64), ("allocation", ctypes.c_uint64), ("allocation_protect", wintypes.DWORD), ("partition", wintypes.WORD),
                ("size", ctypes.c_uint64), ("state", wintypes.DWORD), ("protect", wintypes.DWORD), ("type", wintypes.DWORD)]


class Text(ctypes.Structure):
    _fields_ = [("length", wintypes.USHORT), ("maximum", wintypes.USHORT), ("buffer", ctypes.c_void_p)]


class Performance(ctypes.Structure):
    _fields_ = [("size", wintypes.DWORD)] + [(name, ctypes.c_size_t) for name in (
        "commit", "commit_limit", "commit_peak", "physical", "available", "cache", "kernel", "kernel_paged", "kernel_nonpaged", "page")] + [
        ("handles", wintypes.DWORD), ("processes", wintypes.DWORD), ("threads", wintypes.DWORD)]


class KeyInput(ctypes.Structure):
    _fields_ = [("key", wintypes.WORD), ("scan", wintypes.WORD), ("flags", wintypes.DWORD), ("time", wintypes.DWORD), ("extra", ctypes.c_size_t)]


class Input(ctypes.Structure):
    class Kind(ctypes.Union):
        _fields_ = [("key", KeyInput), ("room", ctypes.c_byte * 32)] # As large as that of the mouse.
    _fields_ = [("type", wintypes.DWORD), ("kind", Kind)]


class Display(ctypes.Structure):
    _fields_ = [("size", wintypes.DWORD), ("name", wintypes.WCHAR * 32), ("text", wintypes.WCHAR * 128), ("flags", wintypes.DWORD),
                ("id", wintypes.WCHAR * 128), ("key", wintypes.WCHAR * 128)]


class Mode(ctypes.Structure):
    """DEVMODEW, as far as it is about screens."""
    _fields_ = [("name", wintypes.WCHAR * 32), ("spec", wintypes.WORD), ("driver", wintypes.WORD), ("size", wintypes.WORD), ("more", wintypes.WORD),
                ("fields", wintypes.DWORD), ("place", wintypes.LONG * 2), ("turned", wintypes.DWORD), ("fixed", wintypes.DWORD),
                ("color", ctypes.c_short * 5), ("form", wintypes.WCHAR * 32), ("pixels", wintypes.WORD), ("bits", wintypes.DWORD),
                ("width", wintypes.DWORD), ("height", wintypes.DWORD), ("flags", wintypes.DWORD), ("frequency", wintypes.DWORD),
                ("rest", wintypes.DWORD * 8)]


class Privilege(ctypes.Structure):
    _pack_ = 4
    _fields_ = [("count", wintypes.DWORD), ("id", ctypes.c_int64), ("attributes", wintypes.DWORD)]


EACH_WINDOW = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)


def declare(library, name, result, *arguments):
    function = getattr(library, name)
    function.restype, function.argtypes = result, arguments
    return function


HANDLE, BOOL, DWORD, POINTER = wintypes.HANDLE, wintypes.BOOL, wintypes.DWORD, ctypes.POINTER
open_process = declare(kernel, "OpenProcess", HANDLE, DWORD, BOOL, DWORD)
close_handle = declare(kernel, "CloseHandle", BOOL, HANDLE)
wait_for = declare(kernel, "WaitForSingleObject", DWORD, HANDLE, DWORD)
terminate = declare(kernel, "TerminateProcess", BOOL, HANDLE, wintypes.UINT)
process_times = declare(kernel, "GetProcessTimes", BOOL, HANDLE, *[POINTER(ctypes.c_uint64)] * 4)
system_times = declare(kernel, "GetSystemTimes", BOOL, *[POINTER(ctypes.c_uint64)] * 3)
snapshot = declare(kernel, "CreateToolhelp32Snapshot", HANDLE, DWORD, DWORD)
first_process = declare(kernel, "Process32FirstW", BOOL, HANDLE, POINTER(ProcessEntry))
next_process = declare(kernel, "Process32NextW", BOOL, HANDLE, POINTER(ProcessEntry))
region_at = declare(kernel, "VirtualQueryEx", ctypes.c_size_t, HANDLE, ctypes.c_void_p, POINTER(Region), ctypes.c_size_t)
memory_info = declare(psapi, "GetProcessMemoryInfo", BOOL, HANDLE, POINTER(Counters), DWORD)
look_at_pages = declare(psapi, "QueryWorkingSetEx", BOOL, HANDLE, ctypes.c_void_p, DWORD)
mapped_file = declare(psapi, "GetMappedFileNameW", DWORD, HANDLE, ctypes.c_void_p, wintypes.LPWSTR, DWORD)
performance = declare(psapi, "GetPerformanceInfo", BOOL, POINTER(Performance), DWORD)
ask_process = declare(ntdll, "NtQueryInformationProcess", wintypes.LONG, HANDLE, ctypes.c_int, ctypes.c_void_p, DWORD, POINTER(DWORD))
this_process = declare(kernel, "GetCurrentProcess", HANDLE)
open_token = declare(advapi, "OpenProcessToken", BOOL, HANDLE, DWORD, POINTER(HANDLE))
find_privilege = declare(advapi, "LookupPrivilegeValueW", BOOL, wintypes.LPCWSTR, wintypes.LPCWSTR, POINTER(ctypes.c_int64))
set_privileges = declare(advapi, "AdjustTokenPrivileges", BOOL, HANDLE, BOOL, POINTER(Privilege), DWORD, ctypes.c_void_p, ctypes.c_void_p)
each_window = declare(user, "EnumWindows", BOOL, EACH_WINDOW, wintypes.LPARAM)
owner_of = declare(user, "GetWindowThreadProcessId", DWORD, wintypes.HWND, POINTER(DWORD))
is_visible = declare(user, "IsWindowVisible", BOOL, wintypes.HWND)
rect_of = declare(user, "GetWindowRect", BOOL, wintypes.HWND, POINTER(wintypes.RECT))
front_window = declare(user, "GetForegroundWindow", wintypes.HWND)
bring_front = declare(user, "SetForegroundWindow", BOOL, wintypes.HWND)
post = declare(user, "PostMessageW", BOOL, wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM)
send_input = declare(user, "SendInput", wintypes.UINT, wintypes.UINT, POINTER(Input), ctypes.c_int)
put_pointer = declare(user, "SetCursorPos", BOOL, ctypes.c_int, ctypes.c_int)
each_display = declare(user, "EnumDisplayDevicesW", BOOL, wintypes.LPCWSTR, DWORD, POINTER(Display), DWORD)
change_mode = declare(user, "ChangeDisplaySettingsExW", wintypes.LONG, wintypes.LPCWSTR, POINTER(Mode), wintypes.HWND, DWORD, ctypes.c_void_p)
size_of_screen = declare(user, "GetSystemMetrics", ctypes.c_int, ctypes.c_int)


class Unknown(Exception):
    """Windows did not answer, so there is no figure."""


def check(good, what):
    if not good:
        raise Unknown(f"{what}: error {ctypes.get_last_error()}")


# ------------------------------------------------------------------------------------------------------------------------- processes

def may_look_everywhere():
    """An administrator has the right to look into every process, but it has to be switched on. The new program closes itself to all others."""
    token, one = HANDLE(), Privilege(1, 0, 2)
    check(open_token(this_process(), 0x28, ctypes.byref(token)), "the rights of this process")
    value = ctypes.c_int64()
    check(find_privilege(None, "SeDebugPrivilege", ctypes.byref(value)), "the name of a right")
    one.id = value.value
    is_done = set_privileges(token, False, ctypes.byref(one), 0, None, None) # Also true if nothing was switched on.
    check(is_done and ctypes.get_last_error() == 0, "the right to look into every process")
    close_handle(token)


def command_line(handle):
    size = DWORD()
    room = ctypes.create_string_buffer(70000)
    if ask_process(handle, 60, room, len(room), ctypes.byref(size)) != 0: # ProcessCommandLineInformation
        return ""
    text = Text.from_buffer(room)
    return ctypes.wstring_at(text.buffer, text.length // 2) if text.buffer else ""


def made_at(handle):
    times = [ctypes.c_uint64() for _ in range(4)]
    return times[0].value if process_times(handle, *map(ctypes.byref, times)) else 0


class Process:
    """One that belongs to the program. The handle keeps its number from being given to another one."""

    def __init__(self, number, handle, file, line, is_first, is_child):
        self.number, self.handle, self.line, self.is_child = number, handle, line, is_child
        self.made = made_at(handle)
        kind = re.search(r"--type=([\w-]+)", line)
        service = re.search(r"--utility-sub-type=(?:\w+\.)*(\w+)", line)
        self.kind = service[1] if service else kind[1] if kind else "program" if is_first else "browser" if file == "msedgewebview2.exe" else file

    def lives(self):
        return wait_for(self.handle, 0) != 0

    def counters(self):
        found = Counters(size=ctypes.sizeof(Counters))
        if not memory_info(self.handle, ctypes.byref(found), ctypes.sizeof(found)):
            check(not self.lives(), f"the memory of a {self.kind}")
            return None
        return found


class Group:
    """
    All processes of a program: the one that was started, what it has started, what those have started, and every other one whose command
    line names the program's own folder. Edge's processes are not all children of the program that shows them, but all of them name it.
    """

    def __init__(self, first, folder):
        self.first, self.folder = first, folder.lower()
        self.all = {}

    def renew(self):
        found = {}
        entry = ProcessEntry(size=ctypes.sizeof(ProcessEntry))
        view = snapshot(2, 0)
        check(view not in (None, ctypes.c_void_p(-1).value), "the list of processes")
        more = first_process(view, ctypes.byref(entry))
        while more:
            found[entry.id] = entry.parent, entry.file.lower()
            more = next_process(view, ctypes.byref(entry))
        close_handle(view)
        others = {number: one for number, one in found.items() if number not in self.all and number > 4}
        opened = {}
        try:
            for number in others:
                handle = open_process(QUERY_LIMITED | SYNCHRONIZE, False, number)
                if handle:
                    opened[number] = (handle, command_line(handle))
            is_new = True
            while is_new:
                is_new = False
                for number, (handle, line) in list(opened.items()):
                    parent, file = others[number]
                    above = self.all.get(parent)            # It may have ended. What it has started still counts.
                    is_child = above is not None and above.made <= made_at(handle)
                    if number == self.first or is_child or self.folder in line.lower():
                        del opened[number]
                        close_handle(handle)
                        self.add(number, file, line, is_child)
                        is_new = True
        finally:
            for handle, _ in opened.values():
                close_handle(handle)

    def add(self, number, file, line, is_child):
        handle = open_process(QUERY | READ | SYNCHRONIZE | TERMINATE, False, number)
        if handle:
            self.all[number] = Process(number, handle, file, line, number == self.first, is_child)
        else:                                               # It has ended in between, or the figures would be too small.
            time.sleep(0.2)
            rest = open_process(QUERY_LIMITED | SYNCHRONIZE, False, number)
            is_alive = rest and wait_for(rest, 0) != 0
            if rest:
                close_handle(rest)
            if is_alive:
                raise Unknown("a process of the program cannot be opened")

    def alive(self):
        self.renew()
        return [process for process in self.all.values() if process.lives()]

    def look(self):
        """Private memory and what was asked for, in MB, by the kind of process, with their number."""
        sums = collections.defaultdict(lambda: [0, 0.0, 0.0])
        for process in self.alive():
            found = process.counters()
            if not found:
                continue
            if not found.private or not found.commit:
                if process.lives():
                    raise Unknown(f"Windows says that a {process.kind} has no private memory")
                continue
            one = sums[process.kind]
            one[0] += 1
            one[1] += found.private / MB
            one[2] += found.commit / MB
        return dict(sums)

    def shared(self):
        """
        What several processes have together, in MB and counted once: memory that they share, and files. Of a page of shared memory
        Windows says how many have it, up to seven, so each of them counts its part. A page of a file is known by its name and place.
        """
        memory, files = 0.0, collections.defaultdict(set)
        for process in self.alive():
            try:
                memory += look_through(process.handle, files)
            except Unknown:
                if process.lives():
                    raise
        return memory * PAGE / MB, sum(map(len, files.values())) * PAGE / MB

    def drawing(self):
        """By the kind of process: the libraries it can draw with, and what its command line says about drawing."""
        said = {}
        for process in self.alive():
            if process.kind not in ("program", "browser", "gpu-process", "renderer"):
                continue
            names = {name for name in loaded(process.handle) if DRAWERS.match(name)} if process.kind != "renderer" else set()
            old = said.setdefault(process.kind, (set(), set()))
            said[process.kind] = (old[0] | names, old[1] | set(SWITCHES.findall(process.line)))
        return {kind: (sorted(names), sorted(switches)) for kind, (names, switches) in said.items()}

    def end(self):
        """Kills what is left, and only that. Returns how many those were."""
        left = self.alive()
        for process in left:
            terminate(process.handle, 1)
        for process in left:
            wait_for(process.handle, 5000)
        return len(left)

    def close(self):
        for process in self.all.values():
            close_handle(process.handle)
        self.all.clear()


def regions(handle):
    region, at = Region(), 0
    while at < HIGHEST and region_at(handle, at, ctypes.byref(region), ctypes.sizeof(region)):
        if region.state == MEM_COMMIT and region.type in (MEM_MAPPED, MEM_IMAGE):
            yield region.base, region.allocation, region.size
        at = region.base + region.size


def file_at(handle, at, names):
    if at not in names:
        room = ctypes.create_unicode_buffer(1024)
        names[at] = room.value.lower() if mapped_file(handle, at, room, len(room)) else ""
    return names[at]


def look_through(handle, files):
    """Adds the pages of files to `files`, and returns the parts of shared memory, in pages."""
    memory, names = 0.0, {}
    for base, allocation, size in regions(handle):
        name = file_at(handle, allocation, names)
        for start in range(base, base + size, 0x4000000):   # 64 MB at a time.
            count = (min(base + size, start + 0x4000000) - start) // PAGE
            pages = array("Q", bytes(16 * count))           # The address of a page, and room for what Windows says about it.
            pages[0::2] = array("Q", range(start, start + count * PAGE, PAGE))
            place, _ = pages.buffer_info()
            check(look_at_pages(handle, place, 16 * count), "the pages of a process")
            # Bit 0: it lies in the memory. Bits 1 to 3: how many have it, 7 at most. Bit 15: it is no copy of its own.
            if name:
                first = (start - allocation) // PAGE
                files[name].update(first + i for i, flags in enumerate(pages[1::2]) if flags & 0x8001 == 0x8001)
            else:
                memory += sum(1 / max(1, flags >> 1 & 7) for flags in pages[1::2] if flags & 0x8001 == 0x8001)
    return memory


def loaded(handle):
    """The names of the libraries in a process."""
    names = {}
    for _, allocation, _ in regions(handle):
        file_at(handle, allocation, names)
    return {name.rsplit("\\", 1)[-1] for name in names.values()}


def prove():
    """Takes 64 MB for this process and 32 MB that others could share, and looks whether both show up as what they are."""
    def now():
        found = Counters(size=ctypes.sizeof(Counters))
        check(memory_info(this_process(), ctypes.byref(found), ctypes.sizeof(found)), "the memory of this process")
        return [found.private / MB, found.commit / MB, look_through(this_process(), collections.defaultdict(set)) * PAGE / MB]
    before = now()
    own = bytearray(b"x") * (64 * MB)
    common = mmap.mmap(-1, 32 * MB)
    common.write(b"x" * (32 * MB))
    more = [after - old for old, after in zip(before, now())]
    common.close()
    if len(own) != 64 * MB or any(abs(found - put) > 4 for found, put in zip(more, (64, 64, 32))):
        raise Unknown(f"64 MB of its own, once as private memory and once as asked for, and 32 MB to share show up as {more}")
    return more


# -------------------------------------------------------------------------------------------------------------------- the whole PC

def whole():
    """What is in use and what was asked for on the whole PC, in MB, and how much there is."""
    found = Performance(size=ctypes.sizeof(Performance))
    check(performance(ctypes.byref(found), ctypes.sizeof(found)), "the memory of the PC")
    return {"used": (found.physical - found.available) * found.page / MB, "commit": found.commit * found.page / MB, "all": found.physical * found.page / MB}


def busy(seconds):
    """How busy the processors are, from 0 to 1."""
    def now():
        idle, core, own = (ctypes.c_uint64() for _ in range(3))
        check(system_times(ctypes.byref(idle), ctypes.byref(core), ctypes.byref(own)), "the times of the processors")
        return idle.value, core.value + own.value           # The core's time has the idle one in it.
    before = now()
    time.sleep(seconds)
    after = now()
    return 1 - (after[0] - before[0]) / max(1, after[1] - before[1])


def cards():
    """The graphics cards that Windows has a screen on or could have one on."""
    names, number, one = [], 0, Display(size=ctypes.sizeof(Display))
    while each_display(None, number, ctypes.byref(one), 0):
        names.append(one.text)
        number += 1
    return sorted(set(names))


def set_screen(width, height):
    """Not for good: Windows forgets it when somebody signs out. Returns the size that the screen has then."""
    mode = Mode(size=ctypes.sizeof(Mode), width=width, height=height, bits=32, fields=0x40000 | 0x80000 | 0x100000)
    if (size_of_screen(0), size_of_screen(1)) != (width, height):
        change_mode(None, ctypes.byref(mode), None, 0, None)
        time.sleep(2)
    put_pointer(size_of_screen(0) - 1, size_of_screen(1) // 2) # Not over the program, and not over a corner that Windows does something with.
    return size_of_screen(0), size_of_screen(1)


def picture(file):
    """Of the whole screen, for whoever wants to see what was measured or why it was not. Nothing depends on it."""
    script = (f"Add-Type -AssemblyName System.Drawing; $picture = New-Object System.Drawing.Bitmap({size_of_screen(0)}, {size_of_screen(1)}); "
              f"[System.Drawing.Graphics]::FromImage($picture).CopyFromScreen(0, 0, 0, 0, $picture.Size); $picture.Save('{file}')")
    # The step runs in PowerShell 7 and hands down where its modules are. The older one of Windows finds them first and cannot load them.
    around = {name: value for name, value in os.environ.items() if name.upper() != "PSMODULEPATH"}
    with contextlib.suppress(OSError, subprocess.SubprocessError):
        subprocess.run(["powershell", "-NoProfile", "-Command", script], check=False, timeout=60, stdin=subprocess.DEVNULL, env=around)


# ------------------------------------------------------------------------------------------------------------- windows and the keyboard

def main_window(number):
    """The largest window of this process that can be seen."""
    found = []

    def each(window, _):
        owner, rect = DWORD(), wintypes.RECT()
        owner_of(window, ctypes.byref(owner))
        if owner.value == number and is_visible(window) and rect_of(window, ctypes.byref(rect)):
            found.append(((rect.right - rect.left) * (rect.bottom - rect.top), window, (rect.right - rect.left, rect.bottom - rect.top)))
        return True
    each_window(EACH_WINDOW(each), 0)
    return max(found)[1:] if found and max(found)[0] > 10000 else (None, None)


def key_input(*moves):
    inputs = (Input * len(moves))()
    for one, (key, flags) in zip(inputs, moves):
        one.type = 1
        one.kind.key = KeyInput(key=key, flags=flags)
    check(send_input(len(moves), inputs, ctypes.sizeof(Input)) == len(moves), "the keyboard")


def bring_to_front(window):
    if front_window() != window:
        # Windows lets a program change the front window while ALT is down. No window sees both the press and the release.
        key_input((ALT, 0))
        bring_front(window)
        key_input((ALT, KEY_UP))
        time.sleep(0.3)
    return front_window() == window


def press_control(key):
    for move in ((CONTROL, 0), (key, 0), (key, KEY_UP), (CONTROL, KEY_UP)):
        key_input(move)
        time.sleep(0.04)


def close_window(window):
    post(window, WM_CLOSE, 0, 0)
