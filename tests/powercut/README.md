# What a power cut leaves behind

Compares the encrypted profiles on Linux with plain ones after a power cut. The same writes go to both, and the encrypted one must not lose more.
By hand, before a release, or after a change in `src/vault/helper`. Not part of `ctest`.

**Nothing is switched off, stopped or broken for this.** The programs write to a practice disk: one file in memory, which `practice_disk` shows
over FUSE while it records every write and every flush. On it lies an ordinary ext4, mounted through a loop device. Everything ends as usual and is
unmounted as usual. Only then `cut` puts together copies of the disk as a power cut would have left it: all that a flush has covered, and some of what
was written later. Such a copy is mounted, and somebody looks what is still there. No disk of the computer is touched.

| File | What it does |
| --- | --- |
| `practice_disk.cpp`, `cut.cpp`, `Record.h` | The practice disk, and the copies out of its record |
| `rig.py`, `run.sh` | Mounting and unmounting, in a mount and network space that nobody else sees |
| `files.py`, `files_test.py`, `sum.py` | Made-up programs: SQLite, a log as LevelDB has it, files that are replaced, overwritten, new |
| `app_test.py`, `page.html`, `worker.js`, `app_sum.py` | Comms Hub itself, with two apps whose page writes into every kind of storage |
| `press.cpp`, `press.json` | A plugin for Qt that presses "Encrypt sign-ins" in the settings of a Comms Hub without a screen |

## Running it

Needs Linux, root (for mounting), `fusermount3`, Python 3, about 2 GB of free memory, and an ordinary user, because the browser does not run as root.

```bash
export POWERCUT_USER=somebody POWERCUT_HOME=/srv/powercut POWERCUT_WORK=/dev/shm/powercut
mkdir -p $POWERCUT_HOME/{bin,pd,disk} $POWERCUT_WORK && install -d -o $POWERCUT_USER -m 700 $POWERCUT_HOME/run
for t in practice_disk cut; do g++ -std=c++20 -O2 -o $POWERCUT_HOME/bin/$t tests/powercut/$t.cpp; done
cp build/comms-hub build/comms-hub-vault $POWERCUT_HOME/bin/

# The plugin. qmake6 has to be the one of the Qt that Comms Hub was built with.
Q=$(qmake6 -query QT_INSTALL_HEADERS); I="-I$Q -I$Q/QtCore -I$Q/QtGui -I$Q/QtWidgets"; P=$POWERCUT_HOME/bin/plugins/generic; mkdir -p $P
$(qmake6 -query QT_HOST_LIBEXECS)/moc $I tests/powercut/press.cpp -o $POWERCUT_WORK/press.moc
g++ -std=c++20 -O2 -fPIC -shared -DQT_PLUGIN -I$POWERCUT_WORK $I tests/powercut/press.cpp -o $P/libpowercutpress.so \
    -L$(qmake6 -query QT_INSTALL_LIBS) -lQt6Widgets -lQt6Gui -lQt6Core

cd tests/powercut
# Made-up programs. The name of a run ends with its kind.
./run.sh files_test.py record a-plain plain 1 1500
./run.sh files_test.py record a-vault vault 1 1500 $POWERCUT_HOME/bin/comms-hub-vault
for k in plain vault; do ./run.sh files_test.py cut a-$k 250 7; done
./sum.py $POWERCUT_WORK/a-*.jsonl

# Comms Hub: the first start, then taking over a plain profile, each with cuts
./run.sh app_test.py record old-plain plain new 60
for k in plain vault; do
    ./run.sh app_test.py record first-$k $k new 12
    ./run.sh app_test.py record over-$k $k $POWERCUT_WORK/old-plain.end.img 10
    for n in first over; do for phase in starting opening writing ending; do ./run.sh app_test.py cut $n-$k $phase 60 7; done; done
done
./app_sum.py $POWERCUT_WORK/{first,over}-*.jsonl

# "Encrypt sign-ins" turned on and off while the pages write, and only ended and started again, to compare
./run.sh app_test.py record old-vault vault $POWERCUT_WORK/old-plain.end.img 60
./run.sh app_test.py record turn-on on $POWERCUT_WORK/old-plain.end.img 8
./run.sh app_test.py record turn-off off $POWERCUT_WORK/old-vault.end.img 8
./run.sh app_test.py record turn-restart restart $POWERCUT_WORK/old-plain.end.img 8
for k in on off restart; do for phase in turning after ending; do ./run.sh app_test.py cut turn-$k $phase 60 7; done; done

# A second cut, into the start after a first one. `record` has printed the numbers of the events, 1338 is only an example.
$POWERCUT_HOME/bin/cut make $POWERCUT_WORK/turn-off.{img,rec} $POWERCUT_WORK/first.img 1338 none 1
./run.sh app_test.py record second-rest rest $POWERCUT_WORK/first.img 4
./run.sh app_test.py cut second-rest opening 25 7
./app_sum.py $POWERCUT_WORK/{turn,second}-*.jsonl
```

- `POWERCUT_LIBRARIES`, `POWERCUT_QT_PLUGINS`: where the libraries are, if the programs do not find them. `POWERCUT_FUSERMOUNT`: a folder with
  `fusermount3`, if the system has none.
- Mount options are the last argument of `record`. `,noauto_da_alloc` matters: ext4 writes some files early to help careless programs, and that can
  hide a missing sync.
- `POWERCUT_WAYS`: which cuts, see `cut.cpp`. `torn` alone finds the rarest losses. `POWERCUT_EVENTS=1336-1378`: only between these events.

## Results of 29 December 2026

| | Plain | Encrypted |
| --- | --- | --- |
| Made-up programs, cuts | 700 | 700 |
| Something that a sync had promised is gone | 0 | 0 |
| Comms Hub, cuts, spread over starting, taking over, writing and ending, 1000 of them `torn` only | 2510 | 2510 |
| It starts, the page is there, something new can be stored | 2510 | 2510 |
| A cookie is gone that was there before or was older than a minute | 0 | 0 |
| A new OPFS file is gone though its `flush()` had returned | 235 | 188 |
| The whole IndexedDB is gone, always after a write that was torn within 4096 bytes | 6 | 5 |
| Second starts | 1258 | 1258 |
| What was newly stored in IndexedDB after the cut is gone at the second start | 418 | 267 |
| The same for localStorage | 26 | 27 |

All four kinds of loss happen without the encryption, too. OPFS syncs a new file, but not its entry in the folder. And after a cut a log of the
engine's databases can end in zeros or half a record: the engine writes on behind that and does not find it again, or it throws the database away.
In 445 plain cuts that were tried once more with such ends cut off before the start, neither happened again. Before, it was 77 and 2.

The numbers are for this comparison only. The cuts were put where they hurt, so they do not say how often a real one does harm.

### Turning "Encrypt sign-ins" on and off, 29 December 2026

Two apps that write all the time, and the folder of a removed one with 301 files. Half of it on an ordinary ext4, half with `,noauto_da_alloc`.
Cuts from the press until the end, most of them while the profiles are copied, renamed and deleted. The first column was never encrypted.

| | Only started again | Turned on | Turned off |
| --- | --- | --- | --- |
| Cuts | 180 | 470 | 470 |
| It starts, both pages are there, something new can be stored | 180 | 470 | 470 |
| In the end encrypted, and nothing can be read beside that | - | 408 | 69 |
| In the end in the clear, all of it, without a vault | 180 | 62 | 401 |
| A cookie is gone that was there before or was older than a minute | 0 | 0 | 0 |
| A file of the removed app is not what it was | - | 0 | 0 |
| The whole IndexedDB of an app is gone | 0 | 4 | 0 |
| CacheStorage is gone, all but once with `,noauto_da_alloc` | 70 | 36 | 57 |
| Second starts | 90 | 238 | 236 |
| What was newly stored in IndexedDB after the cut is gone at the second start | 33 | 120 | 143 |
| Every fifth that is still encrypted and has lost nothing is turned off again: in the clear, with all in it | - | 54 of 54 | 3 of 3 |
| **A second cut**, into the start after a first one | 150 | 225 | 225 |
| It starts, both pages are there, something new can be stored | 150 | 225 | 225 |
| A cookie or a file of the removed app is gone | 0 | 0 | 0 |
| The whole IndexedDB of an app is gone | 73 | 15 | 33 |

All of this happens in a folder in the clear, too. The IndexedDB goes for the reason above: a cut leaves half a record at the end of a log, the
engine writes on behind it, and the next start throws the database away. That needs no second cut. After 16 first cuts the pages wrote for four
seconds, Comms Hub ended as usual, and at the next start the IndexedDB of an app was empty 11 times, 5 of them in a folder never encrypted.
Nothing of that kind (0 of 63 second starts) after cuts between the moment when the copies in the clear count and the first page.

Copying kept that window open for longer than it had to be. So `TakeOver` and `GiveBack` now have the disk write out the old profiles before they
begin. These two tables are from before that. Tried with the same scenes and with nothing else changed, what was new in IndexedDB was gone at the
second start in 0 of 20 cuts while turning off (before: 14 of 31) and in 0 of 10 while turning on (9 of 10), and after 50 second cuts no IndexedDB
was gone as a whole (17 of 50).

## Reading it

- **The plain folder loses something, too.** Qt WebEngine does not sync everything, and after a cut its databases can end in zeros. So the two columns
  are to be compared: the encrypted one may not have more of any kind, and with the made-up programs neither may lose anything.
- **Does it notice a fault at all?** Give `files_test.py record` a damaged helper. One that wrote the header of a file only when it was closed lost
  something in 60 of 60 cuts, one that answered a sync before the disk had it in 31 of 60. With the way `liar` the disk itself is the liar, and both
  kinds lost something (40 and 43 of 60). For Comms Hub `POWERCUT_PROGRAM` names a copy beside such a helper, only for `record`.
- **The syncs in `TakeOver.cpp` and `GiveBack.cpp` are needed** (`FolderCopy::syncDisk`). Recorded with a damaged Comms Hub, 40 cuts each where it
  hurts, and in how many of them something of the old profiles was gone for good, mostly all of it:

  | | ext4 | `,noauto_da_alloc` |
  | --- | --- | --- |
  | Turning on without the sync | 0 | 36 |
  | Turning off without it | - | 0 of 80 |
  | Turning off without it, and without the `posix_fadvise` in `FolderCopy::compareFile`, which happens to write the files as well | 35 | 31 |
  | Turning off, decided before the sync | 26 | 26 |
  | None of these faults, cuts at the same places | 0 of 80 | 0 of 80 |

  So after every change to the way in or back, also run it with that option. One that deleted the old key before the new one was in `vault.json`
  could not open the profiles any more after 4 of 60 cuts.
- The first table is of a Comms Hub that always encrypted. Since then it does so only once "Encrypt sign-ins" is on, and `app_test.py` turns it on
  for the kind `vault`.
- What a real disk does when the power goes is only imitated: whole writes and pieces of 4096 or 512 bytes are there or not. Tried on ext4 only.
