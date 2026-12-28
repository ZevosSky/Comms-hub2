#!/usr/bin/env python3
"""Makes a proof.json as GitHub does, but signed by an authority of our own. For tests: no real program trusts it.

  make_proof.py authority <folder>                      a new authority: authority.der, and authority.key to sign with
  make_proof.py prove <folder> <version> <file>...      prints the proof.json of these files, signed by it
  make_proof.py cases <file>                            writes the wrong ones that tests/tst_update_proof.cpp reads, with a new
                                                        authority whose key is thrown away

A test build takes <folder> as COMMSHUB_UPDATE_TEST, see src/update/Module.cmake. Needs the program openssl.
"""
import base64
import datetime
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

REPOSITORY, NUMBER = "ZevosSky/Comms-hub2", "1" # The number that a test build expects.
WORKFLOW, ENVIRONMENT = ".github/workflows/release.yml", "release"
GITHUB = "https://token.actions.githubusercontent.com"
KIND, STATEMENT, BUILT = "application/vnd.in-toto+json", "https://in-toto.io/Statement/v1", "https://slsa.dev/provenance/v1"
OURS = "1.3.6.1.4.1.57264.1."
USAGE, NAMES, AUTHORITY, PURPOSE = "2.5.29.15", "2.5.29.17", "2.5.29.19", "2.5.29.37"
CODE, CLIENT = "1.3.6.1.5.5.7.3.3", "1.3.6.1.5.5.7.3.2"
UTC = datetime.timezone.utc


def openssl(*arguments, data=None):
    return subprocess.run(["openssl", *map(str, arguments)], input=data, capture_output=True, check=True).stdout


def der(kind, *parts):
    body = b"".join(parts)
    if len(body) < 128:
        return bytes([kind, len(body)]) + body
    size = len(body).to_bytes((len(body).bit_length() + 7) // 8, "big")
    return bytes([kind, 0x80 | len(size)]) + size + body


def number(value):
    return der(2, value.to_bytes(value.bit_length() // 8 + 1, "big", signed=True))


def oid(text):
    first, second, *rest = map(int, text.split("."))
    body = bytes([first * 40 + second])
    for part in rest:
        digits = [part & 0x7F]
        while part := part >> 7:
            digits.insert(0, part & 0x7F | 0x80)
        body += bytes(digits)
    return der(6, body)


def text(value, kind=0x0C):
    return der(kind, value.encode())


def name(value):
    return der(0x30, der(0x31, der(0x30, oid("2.5.4.3"), text(value, 0x13)))) if value else der(0x30)


def day(time):
    return der(0x17, time.strftime("%y%m%d%H%M%SZ").encode())


def new_key(path, kind="prime256v1"):
    options = {"rsa": ["RSA", "-pkeyopt", "rsa_keygen_bits:2048"], "ed25519": ["ED25519"]}.get(kind, ["EC", "-pkeyopt", f"ec_paramgen_curve:{kind}"])
    openssl("genpkey", "-algorithm", *options, "-out", path)
    return path


def public(key):
    return openssl("pkey", "-in", key, "-pubout", "-outform", "DER")


def certificate(signer, issuer, subject, key, first, last, extensions):
    """`extensions`: (id, critical, DER). `key`: a file with a secret one, or the DER of a public one."""
    algorithm = der(0x30, oid("1.2.840.10045.4.3.3")) # ECDSA with SHA-384.
    said = der(0x30, der(0xA0, number(2)), number(77), algorithm, name(issuer), der(0x30, day(first), day(last)), name(subject),
               key if isinstance(key, bytes) else public(key),
               der(0xA3, der(0x30, *(der(0x30, oid(i), der(1, b"\xff") if critical else b"", der(4, value)) for i, critical, value in extensions))))
    return der(0x30, said, algorithm, der(3, b"\0" + openssl("dgst", "-sha384", "-sign", signer, data=said)))


def new_authority(folder, called="test-authority"):
    key = new_key(folder / "authority.key", "secp384r1")
    now = datetime.datetime.now(UTC)
    usage = [(USAGE, True, bytes.fromhex("03020106")), (AUTHORITY, True, der(0x30, der(1, b"\xff"), number(0)))]
    made = certificate(key, called, called, key, now - datetime.timedelta(days=1), now + datetime.timedelta(days=3650), usage)
    (folder / "authority.der").write_bytes(made)


def signed(kind, payload, key, digest="-sha256"):
    return openssl("dgst", digest, "-sign", key, data=b"DSSEv1 %d %s %d %s" % (len(kind), kind.encode(), len(payload), payload))


class Proof:
    """One that is right in everything, until a test changes something in it."""

    def __init__(self, folder, version, files):
        """`files`: name -> SHA-256 as text."""
        self.folder, self.issuer, self.signer = folder, "test-authority", folder / "authority.key"
        self.leaf, self.public = new_key(folder / "leaf.key"), None
        self.first = datetime.datetime.now(UTC)
        tag = f"refs/tags/v{version}"
        self.names = [(0x86, f"https://github.com/{REPOSITORY}/{WORKFLOW}@{tag}")]
        self.facts = {8: GITHUB, 11: "github-hosted", 12: f"https://github.com/{REPOSITORY}", 14: tag, 15: NUMBER, 20: "push", 23: ENVIRONMENT}
        self.usage, self.purposes, self.more = "03020780", [CODE], []
        self.statement = {"_type": STATEMENT, "subject": [{"name": n, "digest": {"sha256": h}} for n, h in files.items()],
                          "predicateType": BUILT, "predicate": {"buildDefinition": {}, "runDetails": {}}}
        self.kind = KIND

    def extensions(self):
        result = [(USAGE, True, bytes.fromhex(self.usage))] if self.usage else []
        if self.purposes:
            result.append((PURPOSE, False, der(0x30, *map(oid, self.purposes))))
        if self.names:
            result.append((NAMES, True, der(0x30, *(text(value, kind) for kind, value in self.names))))
        for i, value in self.facts.items():
            if value is not None:
                result.append((f"{OURS}{i}", False, value if isinstance(value, bytes) else text(value)))
        return result + self.more

    def certificate(self):
        return certificate(self.signer, self.issuer, "", self.public or self.leaf, self.first, self.first + datetime.timedelta(minutes=10), self.extensions())

    def payload(self):
        return self.statement if isinstance(self.statement, bytes) else json.dumps(self.statement).encode()

    def bundle(self, signature=None, certificate=None, payload=None):
        payload = payload or self.payload()
        def coded(data):
            return base64.b64encode(data).decode()
        return {"mediaType": "application/vnd.dev.sigstore.bundle.v0.3+json",
                "verificationMaterial": {"tlogEntries": [], "certificate": {"rawBytes": coded(certificate or self.certificate())}},
                "dsseEnvelope": {"payload": coded(payload), "payloadType": self.kind,
                                 "signatures": [{"sig": coded(signed(self.kind, payload, self.leaf) if signature is None else signature)}]}}


def cases(work):
    """Every (what is wrong, doubt, reason, proof) that needs a signature. The wrong JSON around it is made by the test itself."""
    version, setup = "2.1.0", "Comms-Hub-Native-Setup.exe"
    files = {setup: hashlib.sha256(b"setup").hexdigest(), f"comms-hub-native_{version}_amd64.deb": hashlib.sha256(b"deb").hexdigest()}
    place = f"https://github.com/{REPOSITORY}"
    web = 0x86
    result = []

    def case(what, doubt, reason, change=None, **made):
        proof = Proof(work, version, files)
        if change:
            change(proof)
        result.append({"name": what, "doubt": doubt, "reason": reason, "bundle": json.dumps(proof.bundle(**made), separators=(",", ":"))})

    def certified(what, doubt, reason, **values):
        def change(proof):
            for key, value in values.items():
                setattr(proof, key, value)
        case(what, doubt, reason, change)

    def fact(what, doubt, reason, **values): # f8="..." for number 8.
        case(what, doubt, reason, lambda proof: proof.facts.update({int(key[1:]): value for key, value in values.items()}))

    case("right", "none", "")

    other = "It is for another version, or from another workflow."
    for what, value in {
            "another repository": f"https://github.com/somebody/Comms-hub2/{WORKFLOW}@refs/tags/v{version}",
            "a repository whose name begins like ours": f"{place}x/{WORKFLOW}@refs/tags/v{version}",
            "another workflow": f"{place}/.github/workflows/build.yml@refs/tags/v{version}",
            "a branch": f"{place}/{WORKFLOW}@refs/heads/main",
            "a branch with the name of the tag": f"{place}/{WORKFLOW}@refs/heads/v{version}",
            "a pull request": f"{place}/{WORKFLOW}@refs/pull/1/merge",
            "an older version": f"{place}/{WORKFLOW}@refs/tags/v2.0.9",
            "a version that begins like ours": f"{place}/{WORKFLOW}@refs/tags/v{version}1",
            "a tag that goes on": f"{place}/{WORKFLOW}@refs/tags/v{version}-beta",
            "in small letters": f"{place}/{WORKFLOW}@refs/tags/v{version}".lower(),
            "not https": f"http://github.com/{REPOSITORY}/{WORKFLOW}@refs/tags/v{version}",
            "a name with a zero byte behind it": f"{place}/{WORKFLOW}@refs/tags/v{version}\0.example"}.items():
        certified(f"name: {what}", "wrong", other, names=[(web, value)])
    right = (web, f"{place}/{WORKFLOW}@refs/tags/v{version}")
    certified("name: a second one", "wrong", other, names=[right, (web, "https://example.com/")])
    certified("name: a second one before it", "wrong", other, names=[(web, "https://example.com/"), right])
    certified("name: twice the same", "wrong", other, names=[right, right])
    certified("name: as a mail address", "wrong", other, names=[(0x81, right[1])])
    certified("name: as a host", "wrong", other, names=[(0x82, right[1])])
    certified("name: none", "unknown", "The certificate has no name.", names=[])
    certified("name: another version, and ours in the tag only", "wrong", other, names=[(web, f"{place}/{WORKFLOW}@refs/tags/v2.0.9")])

    fact("fact: our workflow, used by another repository", "wrong", "It comes from another repository.", f12="https://github.com/somebody/else")
    fact("fact: another repository of our name", "wrong", "It comes from another repository of the same name.", f15="2")
    fact("fact: a number that begins like ours", "wrong", "It comes from another repository of the same name.", f15="11")
    fact("fact: a branch", "wrong", "It was not made from the tag of this version.", f14="refs/heads/main")
    fact("fact: an older tag", "wrong", "It was not made from the tag of this version.", f14="refs/tags/v2.0.9")
    fact("fact: a machine of somebody's own", "wrong", "It was not made on a machine of GitHub.", f11="self-hosted")
    fact("fact: not from GitHub", "wrong", "It does not come from GitHub.", f8="https://gitlab.com")
    fact("fact: nobody has approved", "wrong", "Nobody has approved it.", f23=None)
    fact("fact: approved for something else", "wrong", "Nobody has approved it.", f23="test")
    fact("fact: empty approval", "wrong", "Nobody has approved it.", f23="")
    for number_ in (8, 11, 12, 14, 15):
        fact(f"fact: {number_} is missing", "unknown", "The certificate leaves something out.", **{f"f{number_}": None})
    left_out = "The certificate leaves something out."
    fact("fact: a number and no text", "unknown", left_out, f15=number(1))
    fact("fact: another kind of text", "unknown", left_out, f15=text(NUMBER, 0x13))
    fact("fact: something behind it", "unknown", left_out, f15=text(NUMBER) + b"\0")
    fact("fact: longer than it says", "unknown", left_out, f15=b"\x0c\x00" + NUMBER.encode())
    fact("fact: shorter than it says", "unknown", left_out, f15=b"\x0c\x05" + NUMBER.encode())
    fact("fact: a length in a longer form", "unknown", left_out, f15=b"\x0c\x81\x01" + NUMBER.encode())
    fact("fact: a length without an end", "unknown", left_out, f15=b"\x0c\x80" + NUMBER.encode() + b"\0\0")
    fact("fact: a length of 4 GB", "unknown", left_out, f15=b"\x0c\x84\xff\xff\xff\xff" + NUMBER.encode())
    fact("fact: nothing at all", "unknown", left_out, f15=b"")

    purpose = "The certificate is for another purpose."
    certified("purpose: signing in", "unknown", purpose, purposes=[CLIENT])
    certified("purpose: code and signing in", "unknown", purpose, purposes=[CODE, CLIENT])
    certified("purpose: none", "unknown", purpose, purposes=[])
    certified("use: signs certificates", "unknown", purpose, usage="03020204")
    certified("use: signatures and certificates", "unknown", purpose, usage="03020284")
    certified("use: none", "unknown", purpose, usage="")
    certified("an authority itself", "unknown", purpose, more=[(AUTHORITY, False, der(0x30, der(1, b"\xff")))])
    certified("a word about not being one", "unknown", purpose, more=[(AUTHORITY, False, der(0x30))])
    condition = "The certificate has a condition that this version does not know."
    certified("a condition that nobody knows", "unknown", condition, more=[("1.3.6.1.4.1.11129.2.4.3", True, b"\x05\x00")])
    certified("the condition to be an authority", "unknown", condition, more=[(AUTHORITY, True, der(0x30, der(1, b"\xff")))])
    twice = "The certificate says something twice."
    certified("the approval twice", "unknown", twice, more=[(f"{OURS}23", False, text("test"))])
    certified("the name twice", "unknown", twice, more=[(NAMES, True, der(0x30, text("https://example.com/", web)))])

    key = "The certificate has a key of another kind."
    for kind in ("secp384r1", "secp256k1", "rsa", "ed25519"):
        def change(proof, kind=kind):
            proof.leaf = new_key(work / "other.key", kind)
        case(f"key: {kind}", "unknown", key, change, signature=b"0")

    def altered(change):
        def apply(proof):
            proof.public = change(public(proof.leaf))
        return apply

    curve = oid("1.2.840.10045.3.1.7")
    case("key: for another use of the curve", "unknown", key, altered(lambda k: der(0x30, der(0x30, oid("1.3.132.1.12"), curve), k[-68:])))
    case("key: the curve not named", "unknown", key, altered(lambda k: der(0x30, der(0x30, oid("1.2.840.10045.2.1"), der(5)), k[-68:])))
    case("key: in the short form", "unknown", key,
         altered(lambda k: der(0x30, der(0x30, oid("1.2.840.10045.2.1"), curve), der(3, bytes([0, 2 + k[-1] % 2]) + k[-64:-32]))))
    case("key: not on the curve", "wrong", "The signature does not fit.", altered(lambda k: k[:-1] + bytes([k[-1] ^ 1])))

    nobody = "The certificate comes from nobody that this version knows."
    stranger = work / "stranger"
    stranger.mkdir()
    new_authority(stranger)
    certified("another authority of the same name", "unknown", nobody, signer=stranger / "authority.key")
    certified("our authority under another name", "unknown", nobody, issuer="somebody")
    certified("signed by itself", "unknown", nobody, signer=work / "leaf.key")
    certified("signed by the key of a release", "unknown", nobody, signer=new_key(work / "older.key"))
    now = datetime.datetime.now(UTC)
    certified("before the authority began", "unknown", nobody, first=now - datetime.timedelta(days=2))
    certified("after the authority has ended", "unknown", nobody, first=now + datetime.timedelta(days=3651))

    # From here on the parts of one proof, one of them exchanged for something else.
    elsewhere = Proof(work, version, files).certificate()
    proof = Proof(work, version, files) # Has made a new key.
    made, payload = proof.certificate(), proof.payload()
    # One whose first number needs a zero in front, so that it does not count as below zero, and whose second one needs none. Then
    # each way to write them wrong is wrong in the writing only.
    while True:
        good = signed(KIND, payload, proof.leaf)
        r, s = good[4:4 + good[3]], good[6 + good[3]:]
        if r[0] == 0 and s[0] != 0:
            break

    def exchanged(what, doubt, reason, **parts):
        bundle = proof.bundle(**{"certificate": made, "signature": good, **parts})
        result.append({"name": what, "doubt": doubt, "reason": reason, "bundle": json.dumps(bundle, separators=(",", ":"))})

    exchanged("a certificate with something behind it", "unknown", nobody, certificate=made + b"\0")
    exchanged("two certificates", "unknown", nobody, certificate=made + made)
    exchanged("half a certificate", "unknown", nobody, certificate=made[:len(made) // 2])
    exchanged("no certificate", "unknown", nobody, certificate=b"0")

    unfit = "The signature does not fit."
    newer = json.loads(payload)
    newer["subject"][0]["digest"]["sha256"] = hashlib.sha256(b"something else").hexdigest()
    exchanged("other files under the old signature", "wrong", unfit, payload=json.dumps(newer).encode())
    exchanged("the certificate of another run", "wrong", unfit, certificate=elsewhere)

    def signature_case(what, value):
        exchanged(f"signature: {what}", "wrong", unfit, signature=value)

    signature_case("of the text alone", openssl("dgst", "-sha256", "-sign", proof.leaf, data=payload))
    signature_case("of the text as another kind", signed("text/plain", payload, proof.leaf))
    signature_case("with SHA-384", signed(KIND, payload, proof.leaf, "-sha384"))
    signature_case("of the authority", signed(KIND, payload, proof.signer))
    signature_case("empty", b"\0")
    signature_case("only the two numbers", r.lstrip(b"\0").rjust(32, b"\0") + s.lstrip(b"\0").rjust(32, b"\0"))
    signature_case("something behind it", good + b"\0")
    signature_case("something behind the numbers", der(0x30, der(2, r), der(2, s), b"\0"))
    signature_case("three numbers", der(0x30, der(2, r), der(2, s), number(1)))
    signature_case("one number", der(0x30, der(2, r)))
    signature_case("a needless zero", der(0x30, der(2, r), der(2, b"\0" + s)))
    signature_case("zeros", der(0x30, number(0), number(0)))
    signature_case("empty numbers", der(0x30, der(2), der(2)))
    signature_case("below zero", der(0x30, der(2, r[1:]), der(2, s)))
    order = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
    signature_case("the size of the curve", der(0x30, number(order), number(order)))
    signature_case("one more than that", der(0x30, number(order + 1), number(order + 1)))
    signature_case("33 bytes", der(0x30, number((1 << 256) + int.from_bytes(r, "big")), der(2, s)))
    signature_case("the numbers exchanged", der(0x30, der(2, s), der(2, r)))

    kind = "The proof has a form that this version cannot read."
    certified("another kind of text", "unknown", kind, kind="text/plain")
    another = "The proof says something else than who has built it."
    lists = "The proof has a list of files that this version cannot read."

    def says(what, reason, **values):
        def change(proof):
            proof.statement.update(values)
        case(f"statement: {what}", "unknown", reason, change)

    says("only looked at", another, predicateType="https://spdx.dev/Document/v2.3")
    says("an older form of it", another, _type="https://in-toto.io/Statement/v0.1")
    says("no kind", another, predicateType=None)
    says("a number as its kind", another, predicateType=1)
    hash_ = files[setup]
    for what, subject in {
            "no files": [], "no list": {"name": setup, "digest": {"sha256": hash_}}, "a file without a hash": [{"name": setup}],
            "only another kind of hash": [{"name": setup, "digest": {"sha512": hash_ * 2}}], "a hash that is a number": [{"name": setup, "digest": {"sha256": 1}}],
            "a hash in capitals": [{"name": setup, "digest": {"sha256": hash_.upper()}}], "a hash with a blank": [{"name": setup, "digest": {"sha256": hash_ + " "}}],
            "half a hash": [{"name": setup, "digest": {"sha256": hash_[:32]}}], "a longer hash": [{"name": setup, "digest": {"sha256": hash_ + "00"}}],
            "an empty hash": [{"name": setup, "digest": {"sha256": ""}}],
            "a file without a name": [{"digest": {"sha256": hash_}}], "a name that is a number": [{"name": 1, "digest": {"sha256": hash_}}],
            "a name twice": [{"name": setup, "digest": {"sha256": hash_}}, {"name": setup, "digest": {"sha256": files[f'comms-hub-native_{version}_amd64.deb']}}],
            "a good file and a bad one": [{"name": setup, "digest": {"sha256": hash_}}, {"name": "x", "digest": {}}]}.items():
        says(what, lists, subject=subject)

    text_ = json.dumps(Proof(work, version, files).statement)
    for what, reason, value in (
            ("a field twice", another, text_[:-1] + ', "subject": []}'), ("the same field, spelled in another way", another, text_[:-1] + ', "\\u0073ubject": []}'),
            ("a hash twice", another, text_.replace('"sha256": ', f'"sha256": "{"0" * 64}", "sha256": ', 1)), ("no JSON", another, "yes"),
            ("a list", another, f"[{text_}]"), ("something behind it", another, text_ + "{}")):
        certified(f"statement: {what}", "unknown", reason, statement=value.encode())
    return result


def main():
    command, *rest = sys.argv[1:] or [""]
    if command == "authority" and len(rest) == 1:
        Path(rest[0]).mkdir(parents=True, exist_ok=True)
        new_authority(Path(rest[0]))
    elif command == "prove" and len(rest) >= 3:
        # The key of the release lives only in here, as it does with GitHub.
        with tempfile.TemporaryDirectory() as work:
            for file in ("authority.key", "authority.der"):
                Path(work, file).write_bytes(Path(rest[0], file).read_bytes())
            files = {Path(file).name: hashlib.sha256(Path(file).read_bytes()).hexdigest() for file in rest[2:]}
            print(json.dumps(Proof(Path(work), rest[1], files).bundle(), separators=(",", ":")))
    elif command == "cases" and len(rest) == 1:
        with tempfile.TemporaryDirectory() as work:
            new_authority(Path(work))
            made = cases(Path(work))
            authority = base64.b64encode(Path(work, "authority.der").read_bytes()).decode()
        lines = ",\n".join(json.dumps(one) for one in made)
        Path(rest[0]).write_text(f'{{"authority": "{authority}", "cases": [\n{lines}\n]}}\n', encoding="utf-8")
        print(f"{len(made)} cases")
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
