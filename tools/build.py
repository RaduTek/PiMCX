#!/usr/bin/env python3
"""Builds pimcx.exe on this PC, without Platform Builder, for quick tests.

    python tools/build.py [--board raspi1|raspi2] [--rebuild] [--run [options] | --replay [file] [--with=options]]
    python tools/build.py --log

Takes the files, options and libraries from the "sources" files, as the OS design's subproject does, the
compiler and headers from the build VM's C:\\WINCE700 (WINCE_ROOT, default Z:\\) and the libraries of
Windows CE from the OS design's own build for the board. The result is in temp/build/<board>. The image
does not take it from there: it builds its own.

--run ends the copy on the Pi, replaces it (in \\Temp) and starts it, through CEonPi's
utils/bench.py. Everything after it goes to the program. --log fetches its log to temp/pimcx.log.

--replay lets it draw a recording and prints the frame times. With a file, that is copied to
the Pi first; without one, the recording that is there is used. --with=-software draws without
OpenGL ES, --with=-compare draws both ways and compares.
"""
import argparse
import concurrent.futures
import json
import os
import re
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WINCE = os.environ.get("WINCE_ROOT", "Z:\\")
DESIGN = os.path.join(ROOT, "os", "PiMCX", "Wince700")
CPUS = {"raspi1": "ARMV6", "raspi2": "ARMV7"}
BIN = os.path.join(WINCE, "sdk", "bin", "i386", "arm")
BENCH = os.path.join(os.path.dirname(ROOT), "CEonPi", "utils", "bench.py")
FOLDERS = ["core", "platform/shared", "platform/ce", "app"]

# What Platform Builder passes (C:\\WINCE700\\build.log), except debug information in the object files.
# The settings in sources.cmn have to be repeated here
CFLAGS = ["/nologo", "/Gy", "/c", "/Ox", "/Os", "/GF", "/Z7", "/DTHUMBSUPPORT", "/D_CRT_SECURE_NO_DEPRECATE",
          "/D_USE_32BIT_TIME_T", "/DUNICODE", "/D_UNICODE", "/DUNDER_CE=700", "/D_WIN32_WCE=0x700", "/DWIN32", "/DSTRICT",
          "/DARM", "/D_ARM_", "/D_MIDL_USE_GUIDDEF_", "/DNDEBUG=1", "/DINTERNATIONAL", "/DINTLMSG_CODEPAGE=1252",
          "/QRfpe-", "/QRinterwork-return", "/Zc:wchar_t-", "/Zc:forScope-", "/wd4867", "/wd4430", "/wd4603", "/wd4627",
          "/wd4100", "/wd4201", "/wd4115", "/wd4214", "/wd4049", "/wd4505", "/W3", "/EHs", "/GR-"]
LFLAGS = ["/nologo", "/INCREMENTAL:NO", "/MANIFEST:NO", "/NODEFAULTLIB", "/DEBUG", "/OPT:REF", "/OPT:ICF",
          "/LARGEADDRESSAWARE", "/subsystem:windowsce,7.00", "/MACHINE:THUMB"]


def read_sources(folder, macros):
    """The settings of a "sources" file, with sources.cmn before it. No conditions, only NAME=value."""
    macros = dict(macros)
    for path in (os.path.join(ROOT, "sources.cmn"), os.path.join(ROOT, folder, "sources")):
        with open(path) as f:
            text = re.sub(r"^#.*\n", "", f.read(), flags=re.M)
        for line in re.sub(r"\\[ \t]*\n", " ", text).splitlines():
            name, found, value = line.partition("=")
            if found:
                macros[name.strip()] = re.sub(r"\$\((\w+)\)", lambda m: macros.get(m.group(1), ""), value).strip()
    return macros


def read_project(cpu):
    """Returns the files with their options, the libraries and the linker's options"""
    built = os.path.join(DESIGN, "%s_%s_Retail" % ({c: b for b, c in CPUS.items()}[cpu], cpu), "cesysgen")
    macros = {"_WINCEROOT": WINCE.rstrip("\\/"), "_PUBLICROOT": os.path.join(WINCE, "public"), "_CPUINDPATH": cpu + "\\retail",
              "SG_OUTPUT_ROOT": built, "_COMMONSDKROOT": os.path.join(built, "sdk")}
    files = []
    for folder in FOLDERS:
        settings = read_sources(folder, macros)
        options = ["/D" + cpu, "/QRarch" + cpu[-1]]
        options += ["/I" + d.strip() for d in settings["INCLUDES"].split(";") if d.strip()]
        files += [(os.path.normpath(os.path.join(ROOT, folder, s)), options) for s in settings["SOURCES"].split()]
    # The last one is the program; its own libraries are not needed, the files are linked together
    libs = [l for l in settings["TARGETLIBS"].split() if not l.startswith("..")]
    return files, libs, [settings["LDEFSTACK"], "/ENTRY:" + settings["EXEENTRY"]]


def environment():
    env = dict(os.environ)
    env.pop("INCLUDE", None)
    env.pop("LIB", None)
    env["PATH"] = BIN + ";" + os.path.dirname(BIN) + ";" + env["PATH"]     # mspdb80.dll
    return env


def compile_one(source, options, out, env):
    """Returns (ok, text). The headers used are kept for the next build."""
    obj = os.path.join(out, os.path.splitext(os.path.basename(source))[0] + ".obj")
    r = subprocess.run([os.path.join(BIN, "cl.exe")] + CFLAGS + options + ["/showIncludes", "/Fo" + obj, source],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    used, text = [source], []
    for line in r.stdout.decode("mbcs", "replace").splitlines():
        m = re.match(r"Note: including file:\s*(.*)", line)
        if not m:
            text.append(line)
        elif os.path.normcase(os.path.abspath(m.group(1))).startswith(os.path.normcase(ROOT)):
            used.append(os.path.abspath(m.group(1)))
    with open(obj + ".json", "w") as f:
        json.dump([options, sorted(set(used))] if r.returncode == 0 else None, f)
    return r.returncode == 0, "\n".join(text)


def up_to_date(source, options, out):
    obj = os.path.join(out, os.path.splitext(os.path.basename(source))[0] + ".obj")
    try:
        with open(obj + ".json") as f:
            old_options, used = json.load(f)
        made = os.path.getmtime(obj)
        return old_options == options and all(os.path.getmtime(u) < made for u in used)
    except (OSError, ValueError, TypeError):
        return False


def build(board, rebuild=False):
    """Returns the path of the program, or None"""
    start = time.time()
    sources, libs, options = read_project(CPUS[board])
    for path in [BIN] + libs:
        if not os.path.exists(path):
            print("not found: %s%s" % (path, "" if path == BIN else ". Build the OS design for %s first" % board))
            return None
    out = os.path.join(ROOT, "temp", "build", board)
    os.makedirs(out, exist_ok=True)
    env = environment()
    todo = [s for s in sources if rebuild or not up_to_date(s[0], s[1], out)]
    failed = False
    with concurrent.futures.ThreadPoolExecutor(max_workers=min(6, os.cpu_count() or 1)) as pool:
        for ok, text in pool.map(lambda s: compile_one(s[0], s[1], out, env), todo):
            if not ok or "warning" in text:
                print(text)
            failed = failed or not ok
    if failed:
        return None
    exe = os.path.join(out, "pimcx.exe")
    objects = [os.path.join(out, os.path.splitext(os.path.basename(s[0]))[0] + ".obj") for s in sources]
    r = subprocess.run([os.path.join(BIN, "link.exe")] + LFLAGS + options + ["/OUT:" + exe, "/PDB:" + exe[:-3] + "pdb", "/MAP:" + exe[:-3] + "map"] +
                       libs + objects, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode != 0:
        print(r.stdout.decode("mbcs", "replace"))
        return None
    print("%s: %d of %d files compiled, %d bytes, %.0f s" % (exe, len(todo), len(sources), os.path.getsize(exe), time.time() - start))
    return exe


def run(exe, options):
    target = "\\Temp\\" + os.path.basename(exe)
    subprocess.run([sys.executable, BENCH, "run", target, "-quit"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    r = subprocess.run([sys.executable, BENCH, "put", exe, target])
    if options is None:
        return r.returncode
    return r.returncode or subprocess.run([sys.executable, BENCH, "start", target] + options).returncode


def fetch_log():
    path = os.path.join(ROOT, "temp", "pimcx.log")
    subprocess.run([sys.executable, BENCH, "get", "\\Temp\\pimcx.log", path], stdout=subprocess.DEVNULL, check=True)
    return path


def replay(exe, recording, options):
    if run(exe, None) != 0:
        return 1
    if recording:
        subprocess.run([sys.executable, BENCH, "put", recording, "\\Temp\\pimcx.splash"], check=True)
    r = subprocess.run([sys.executable, BENCH, "run", "--timeout", "600", "\\Temp\\" + os.path.basename(exe)] +
                       options.split() + ["-replay"])
    path = fetch_log()
    with open(path, encoding="mbcs") as f:
        for line in f:
            if re.search(r"UI (now|in total)|the UI is|compare|replay|ERROR|load:", line):
                print(line.rstrip())
    print(path)
    return r.returncode


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--board", choices=sorted(CPUS), default="raspi2", help="default %(default)s")
    p.add_argument("--rebuild", action="store_true", help="compile everything")
    p.add_argument("--run", nargs=argparse.REMAINDER, help="start it on the Pi")
    p.add_argument("--replay", nargs="?", const="", metavar="FILE", help="draw a recording on the Pi")
    p.add_argument("--with", dest="options", default="", help="options of the program for --replay")
    p.add_argument("--log", action="store_true", help="only fetch the log")
    a = p.parse_args()
    if a.log:
        print(fetch_log())
        return 0
    exe = build(a.board, a.rebuild)
    if exe is None:
        return 1
    if a.replay is not None:
        return replay(exe, a.replay, a.options)
    return 0 if a.run is None else run(exe, a.run)


if __name__ == "__main__":
    sys.exit(main())
