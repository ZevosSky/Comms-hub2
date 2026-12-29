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
| `app_test.py`, `page.html`, `worker.js`, `app_sum.py` | Comms Hub itself, with a page that writes into every kind of storage |

## Running it

Needs Linux, root (for mounting), `fusermount3`, Python 3, about 2 GB of free memory, and an ordinary user, because the browser does not run as root.

```bash
export POWERCUT_USER=somebody POWERCUT_HOME=/srv/powercut POWERCUT_WORK=/dev/shm/powercut
mkdir -p $POWERCUT_HOME/{bin,pd,disk} $POWERCUT_WORK && install -d -o $POWERCUT_USER -m 700 $POWERCUT_HOME/run
for t in practice_disk cut; do g++ -std=c++20 -O2 -o $POWERCUT_HOME/bin/$t tests/powercut/$t.cpp; done
cp build/comms-hub build/comms-hub-vault $POWERCUT_HOME/bin/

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
```

- `POWERCUT_LIBRARIES`, `POWERCUT_QT_PLUGINS`: where the libraries are, if the programs do not find them. `POWERCUT_FUSERMOUNT`: a folder with
  `fusermount3`, if the system has none.
- Mount options are the last argument of `record`. `,noauto_da_alloc` matters: ext4 writes some files early to help careless programs, and that can
  hide a missing sync.
- `POWERCUT_WAYS`: which cuts, see `cut.cpp`. `torn` alone finds the rarest losses.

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

## Reading it

- **The plain folder loses something, too.** Qt WebEngine does not sync everything, and after a cut its databases can end in zeros. So the two columns
  are to be compared: the encrypted one may not have more of any kind, and with the made-up programs neither may lose anything.
- **Does it notice a fault at all?** Give `files_test.py record` a damaged helper. One that wrote the header of a file only when it was closed lost
  something in 60 of 60 cuts, one that answered a sync before the disk had it in 31 of 60. With the way `liar` the disk itself is the liar, and both
  kinds lost something (40 and 43 of 60). For Comms Hub `POWERCUT_PROGRAM` names a copy beside such a helper, only for `record`.
- **The sync before the renaming in `TakeOver.cpp` is needed** (`FolderCopy::syncDisk`). Without it nothing was lost on an ordinary ext4. With
  `,noauto_da_alloc` everything of the old profile was gone in 37 of 70 cuts. With the sync: in none of 80. So after every change to the way in or
  back, also run it with that option.
- These numbers are of a Comms Hub that always encrypted. Since then it does so only once "Encrypt sign-ins" is on, and `app_test.py` turns it on
  for the kind `vault`. The way back, when it is turned off, has not been tried like this.
- What a real disk does when the power goes is only imitated: whole writes and pieces of 4096 or 512 bytes are there or not. Tried on ext4 only.
