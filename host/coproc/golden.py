"""Golden ASK exchanges: the exact bytes on the wire for each question the walkthrough asks.

For the QNX side of wfs-ask (lane L8), which sends ASK and parses CMDS or CANNOT. Each exchange is
two files in host/coproc/golden/, raw bytes, never converted (the folder's .gitattributes says so):

  ask-<slug>.req   what wfs-ask sends:   ASK alex mover <n>\\n  then n bytes: the listing, one path
                   per line, then the line "Request: <sentence>\\n". (The server also takes the
                   bare sentence as the last line; the two give the same reply.)
  ask-<slug>.rep   what the coprocessor sends back, recorded through the replay cache, no model:
                   CMDS <k>\\n and k command lines, or CANNOT <reason>\\n

The questions are WALKTHROUGH_ASKS, the `wfs ask "..."` lines of docs/walkthrough.md (the test fails if the
script says otherwise), plus EXTRA_ASKS, which are not walkthrough questions: they give the other reply
shape. The listing (golden/listing-after-scene-5.txt) is the world as D-121 leaves it after Scene 5,
which is what wfs-ask sees at Scene 7. Its contract (SEC-71, matching qnx/ask): one absolute path
per line; a place ends with "/", an object does not. A mv source must be a listed object and its
destination a listed place; an ls or cat argument must be a listed entry, compared as a whole line,
never as a prefix. The server refuses a whole reply that breaks this (replay.cmds_fit_listing), so
a golden CMDS reply is also a proof that its own request's listing allows it.

  python host/coproc/golden.py            check the files against the replay cache (exit 1 if not)
  python host/coproc/golden.py --write    rewrite them, after data/cache/agent.json changed
"""
import argparse
import re
import socket
import sys
import threading
from pathlib import Path

import server as srv
from replay import ROOT, Cache

HERE = Path(__file__).resolve().parent
GOLDEN = HERE / "golden"
WALKTHROUGH_MD = ROOT / "docs" / "walkthrough.md"
LISTING = GOLDEN / "listing-after-scene-5.txt"
CACHE_DIR = ROOT / "data" / "cache"
USER, GROUPS = "alex", "mover"          # docs/walkthrough.md 1.3: most commands
WALKTHROUGH_ASKS = ("pack order 1044",)        # D-120: Scene 7 of docs/walkthrough.md
EXTRA_ASKS = ("delete the apple",)      # the CANNOT shape; not a walkthrough question


def walkthrough_asks(path=WALKTHROUGH_MD):
    """The sentences of every `wfs ask "..."` in the walkthrough script, in order, without repeats."""
    found = re.findall(r'`wfs ask "([^"]+)"`', Path(path).read_text(encoding="utf-8"))
    return list(dict.fromkeys(found))


def slug(sentence):
    return re.sub(r"[^a-z0-9]+", "-", sentence.lower()).strip("-")


def request(sentence, listing=None, bare=False, user=USER, groups=GROUPS):
    """The ASK request bytes for a sentence."""
    listing = LISTING.read_text(encoding="ascii") if listing is None else listing
    last = sentence if bare else "Request: " + sentence
    payload = (listing.rstrip("\n") + "\n" + last + "\n").encode()
    return f"ASK {user} {groups} {len(payload)}\n".encode() + payload


def replay(req, cache_dir=CACHE_DIR):
    """Sends req to a replay-mode server on loopback and returns its reply, byte for byte."""
    server = srv.Server(("127.0.0.1", 0), Cache(cache_dir), "replay")
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        with socket.create_connection(server.server_address, timeout=8) as sock:
            sock.sendall(req)
            f = sock.makefile("rb")
            head = f.readline()
            lines = [head]
            if head.startswith(b"CMDS "):
                lines += [f.readline() for _ in range(int(head.split()[1]))]
            return b"".join(lines)
    finally:
        server.shutdown()
        server.server_close()
        thread.join(5)


def exchanges(asks=None):
    """[(slug, request bytes, reply bytes)] for the walkthrough questions and EXTRA_ASKS."""
    out = []
    for sentence in WALKTHROUGH_ASKS + EXTRA_ASKS if asks is None else asks:
        req = request(sentence)
        out.append((slug(sentence), req, replay(req)))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description="Check or rewrite the golden ASK exchanges")
    ap.add_argument("--write", action="store_true")
    args = ap.parse_args(argv)
    bad = 0
    for name, req, rep in exchanges():
        for ext, data in (("req", req), ("rep", rep)):
            path = GOLDEN / f"ask-{name}.{ext}"
            if args.write:
                GOLDEN.mkdir(exist_ok=True)
                path.write_bytes(data)
            elif not path.is_file() or path.read_bytes() != data:
                print(f"differs: {path.name}")
                bad += 1
    print("written" if args.write else ("golden ASK exchanges differ" if bad else "golden ASK ok"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
