"""The encrypted folder without Comms Hub: starts comms-hub-vault as src/vault/VaultMount.cpp does, with a key that everybody may know.

Only threads of the process that has started it may look into the folder, so whoever uses this has to read and write by itself.
"""
import os
import socket
import struct
import subprocess

KEY = bytes(range(32))


class VaultFolder:
    def __init__(self, helper, stored, lock, place):
        """`stored`: the folder on the disk. `place`: where it is shown in the clear."""
        os.makedirs(stored, mode=0o700, exist_ok=True)
        ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        self.socket = ours

        def three():
            os.dup2(theirs.fileno(), 3)                     # Survives the start, unlike the others.
        self.process = subprocess.Popen([helper, stored, lock, place], preexec_fn=three, close_fds=False, start_new_session=True)
        theirs.close()
        order = struct.pack("=II", 1, 1) + struct.pack("=I32s", 1, KEY) + bytes(36 * 15)
        ours.send(order)
        ours.settimeout(20)
        report = ours.recv(4096)
        version, outcome, error, _ = struct.unpack("=IIiI", report[:16])
        if version != 1 or outcome != 1:
            raise RuntimeError(f"no folder: outcome {outcome}, {error}, {report[16:].split(bytes(1))[0].decode()}")
        self.path = place

    def close(self):
        self.socket.close()
        code = self.process.wait(30)
        if code != 0:
            raise RuntimeError(f"the helper ended with {code}")
