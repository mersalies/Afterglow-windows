#!/usr/bin/env python3
"""File chores for Afterglow, the same on Linux and Windows.

Replaces the shell one-liners the QML used to run through `sh -c` (du, find,
ls -t | prune, curl, stat), so the app needs no POSIX shell.

  fsutil.py measure DIR                       "clips N\\naudio N\\nart N" (bytes)
  fsutil.py prune DIR CLIPS AUDIO ART         keep each cache folder under its limit
  fsutil.py clear DIR                         empty clips/, audio/, art/
  fsutil.py fetch DIR NAME URL FORMAT COOKIES LIMIT CHUNK [--no-playlist]
                                              cached yt-dlp download, prints the file
  fsutil.py art DIR DST SRC LIMIT             cache a cover (URL or local file), prints the file
  fsutil.py lyrics-list DIR                   .lrc/.txt files up to 3 levels deep
  fsutil.py cat FILE                          print a text file

Paths are printed with forward slashes. Exit code 1 means failure.
"""

import os
import re
import shutil
import subprocess
import sys
import time
import urllib.request


def out(path):
    print(path.replace("\\", "/"), flush=True)


def files_newest_first(folder):
    try:
        names = [n for n in os.listdir(folder) if not n.endswith(".part")]
    except OSError:
        return []
    entries = []
    for n in names:
        p = os.path.join(folder, n)
        try:
            st = os.stat(p)
        except OSError:
            continue
        if os.path.isfile(p):
            entries.append((st.st_mtime, st.st_size, p))
    entries.sort(key=lambda e: e[0], reverse=True)
    return entries


def prune(folder, limit):
    """Keep the newest files whose sizes add up to `limit` bytes; drop the rest."""
    total = 0
    for _, size, p in files_newest_first(folder):
        total += size
        if total > limit:
            try:
                os.remove(p)
            except OSError:
                pass  # in use (Windows keeps open files): next time


def sweep_parts(folder, age=3600):
    """Downloads abandoned half-way (.part files older than an hour)."""
    now = time.time()
    try:
        names = os.listdir(folder)
    except OSError:
        return
    for n in names:
        if ".part" in n:
            p = os.path.join(folder, n)
            try:
                if now - os.stat(p).st_mtime > age:
                    os.remove(p)
            except OSError:
                pass


def dir_size(folder):
    total = 0
    for root, _, names in os.walk(folder):
        for n in names:
            try:
                total += os.stat(os.path.join(root, n)).st_size
            except OSError:
                pass
    return total


def touch(p):
    try:
        os.utime(p, None)
    except OSError:
        pass


def cached(folder, name):
    """The finished file `name.*` in `folder`, if there is one."""
    try:
        for n in sorted(os.listdir(folder)):
            if n.startswith(name + ".") and not n.endswith(".part") and ".part" not in n[len(name):]:
                p = os.path.join(folder, n)
                if os.path.isfile(p) and os.path.getsize(p) > 0:
                    return p
    except OSError:
        pass
    return ""


def cmd_measure(base):
    for d in ("clips", "audio", "art"):
        print(d, dir_size(os.path.join(base, d)), flush=True)


def cmd_prune(base, clips, audio, art):
    for d in ("clips", "audio", "art"):
        sweep_parts(os.path.join(base, d))
    prune(os.path.join(base, "clips"), int(clips))
    prune(os.path.join(base, "audio"), int(audio))
    prune(os.path.join(base, "art"), int(art))


def cmd_clear(base):
    for d in ("clips", "audio", "art"):
        p = os.path.join(base, d)
        shutil.rmtree(p, ignore_errors=True)
        if os.path.isdir(p):
            # Windows: files still open (the track playing now) stay; clear the rest.
            for n in os.listdir(p):
                try:
                    os.remove(os.path.join(p, n))
                except OSError:
                    pass
        os.makedirs(p, exist_ok=True)


def cmd_fetch(folder, name, url, fmt, cookies, limit, chunk, *flags):
    os.makedirs(folder, exist_ok=True)
    f = cached(folder, name)
    if not f:
        ytdlp = shutil.which("yt-dlp")
        if not ytdlp:
            print("yt-dlp не найден", file=sys.stderr, flush=True)
            return 1
        args = [ytdlp, "--no-warnings", "-q"]
        if "--no-playlist" in flags:
            args.append("--no-playlist")
        args += ["-N", "8", "--http-chunk-size", chunk, "-f", fmt,
                 "-o", os.path.join(folder, name + ".%(ext)s"), url]
        # Cookies only when YouTube asks to sign in: a signed-in YouTube Music
        # hands out audio only with a PO token and a JS challenge solver, so
        # with cookies every track comes back as "Requested format is not available".
        code, err = run_ytdlp(args)
        if code != 0 and cookies and SIGN_IN.search(err):
            code, err = run_ytdlp(args[:1] + ["--cookies-from-browser", cookies] + args[1:])
        # The last stderr goes to Afterglow (it looks for "DRM protected" and the like).
        sys.stderr.write(err)
        sys.stderr.flush()
        if code != 0:
            return 1
        f = cached(folder, name)
    if not f:
        return 1
    touch(f)
    prune(folder, int(limit))
    out(f)
    return 0


def cmd_art(folder, dst, src, limit):
    os.makedirs(folder, exist_ok=True)
    remote = src.startswith("http://") or src.startswith("https://")
    if not remote:
        # A player may reuse its file for another cover: the time stamp goes in the name.
        try:
            dst = dst + "-" + str(int(os.stat(src).st_mtime))
        except OSError:
            dst = dst + "-0"
    if not (os.path.isfile(dst) and os.path.getsize(dst) > 0):
        part = dst + ".part"
        try:
            if remote:
                data = None
                for attempt in range(3):
                    try:
                        req = urllib.request.Request(src, headers={"User-Agent": "Mozilla/5.0 Afterglow"})
                        with urllib.request.urlopen(req, timeout=15) as r:
                            data = r.read()
                        break
                    except OSError:
                        if attempt == 2:
                            raise
                        time.sleep(0.5)
                with open(part, "wb") as fh:
                    fh.write(data)
            else:
                shutil.copyfile(src, part)
            os.replace(part, dst)
        except OSError:
            try:
                os.remove(part)
            except OSError:
                pass
            return 1
    touch(dst)
    prune(folder, int(limit))
    out(dst)
    return 0


def cmd_lyrics_list(folder):
    os.makedirs(folder, exist_ok=True)
    folder = os.path.normpath(folder)
    for root, dirs, names in os.walk(folder, followlinks=True):
        depth = os.path.relpath(root, folder).count(os.sep) + (0 if root == folder else 1)
        if depth >= 2:
            dirs[:] = []  # find -maxdepth 3: files at most two folders down
        for n in names:
            if n.lower().endswith((".lrc", ".txt")):
                out(os.path.join(root, n))
    return 0


def cmd_cat(path):
    try:
        with open(path, "rb") as fh:
            data = fh.read()
    except OSError:
        return 1
    for enc in ("utf-8-sig", "cp1251", "latin-1"):
        try:
            text = data.decode(enc)
            break
        except UnicodeDecodeError:
            continue
    sys.stdout.write(text)
    sys.stdout.flush()
    return 0


SIGN_IN = re.compile(r"not a bot|Sign in to confirm|age-restricted|members-only|Private video|cookies", re.I)


def run_ytdlp(args):
    p = subprocess.run(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                       encoding="utf-8", errors="replace", **no_window())
    return p.returncode, p.stderr or ""


def no_window():
    """Keep yt-dlp from flashing a console window on Windows."""
    if os.name == "nt":
        return {"creationflags": 0x08000000}  # CREATE_NO_WINDOW
    return {}


COMMANDS = {
    "measure": (cmd_measure, 1),
    "prune": (cmd_prune, 4),
    "clear": (cmd_clear, 1),
    "fetch": (cmd_fetch, 7),
    "art": (cmd_art, 4),
    "lyrics-list": (cmd_lyrics_list, 1),
    "cat": (cmd_cat, 1),
}


def main(argv):
    if len(argv) < 2 or argv[1] not in COMMANDS:
        print(__doc__, file=sys.stderr)
        return 2
    fn, n = COMMANDS[argv[1]]
    args = argv[2:]
    if len(args) < n:
        print(__doc__, file=sys.stderr)
        return 2
    return fn(*args) or 0


if __name__ == "__main__":
    try:
        sys.stdout.reconfigure(encoding="utf-8")
    except (AttributeError, ValueError):
        pass
    sys.exit(main(sys.argv))
