#!/usr/bin/env python3
"""Builds a device project on this PC, without Visual Studio, for quick tests.

    python tools/build.py [project.vcproj] [--rebuild] [--run [options] | --replay [file] [--with=options]]
    python tools/build.py --log

Takes the files and libraries from the .vcproj, the CE 7 compiler from the build
VM's C:\\WINCE700 (WINCE_ROOT, default Z:\\) and headers and libraries from the SDK
export in the RaspiCE OS design (PIMCX_SDK). The result is in temp/build/<name>.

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
import shutil
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WINCE = os.environ.get("WINCE_ROOT", "Z:\\")
SDK = os.environ.get("PIMCX_SDK", os.path.join(
    os.path.dirname(ROOT), "CEonPi", "projects", "RaspiCE", "RaspiCE", "SDKs", "SDK1", "obj", "RaspiCE_Pi2"))
BIN = os.path.join(WINCE, "sdk", "bin", "i386", "arm")
INCLUDE = os.path.join(SDK, "Include", "ARMv4I")
LIB = os.path.join(SDK, "Lib", "ARMv4I")
IMAGE = os.path.join(ROOT, "os", "PiMCX", "bin")
BENCH = os.path.join(os.path.dirname(ROOT), "CEonPi", "utils", "bench.py")

# What Visual Studio 2008 passes for Release (its BuildLog.htm)
CFLAGS = ["/nologo", "/O2", "/Os", "/DNDEBUG", "/D_WIN32_WCE=0x700", "/DUNDER_CE", "/DWINCE", "/D_WINDOWS", "/DARM",
          "/D_ARM_", "/D_UNICODE", "/DUNICODE", "/EHsc", "/MT", "/fp:fast", "/GR-", "/W3", "/c", "/Z7", "/TP", "/QRfpe-",
          "/D_USE_ATTRIBUTES_FOR_SAL=0"]      # notes for code analysis; their header is not in the SDK
# Visual Studio's own libraries for CE are not on this PC; CE's C++ library does the same
LIBS = ["coredll.lib", "corelibc.lib", "ole32.lib", "oleaut32.lib", "uuid.lib", "commctrl.lib"]
LFLAGS = ["/nologo", "/INCREMENTAL:NO", "/MANIFEST:NO", "/NODEFAULTLIB:oldnames.lib", "/NODEFAULTLIB:libcmt.lib", "/NODEFAULTLIB:libcpmt.lib", "/DEBUG", "/STACK:262144,4096",
          "/OPT:REF", "/OPT:ICF", "/ENTRY:WinMainCRTStartup", "/DYNAMICBASE:NO", "/subsystem:windowsce,7.00",
          "/MACHINE:THUMB"]


def read_project(path):
    root = ET.parse(path).getroot()
    folder = os.path.dirname(os.path.abspath(path))
    release = [c for c in root.iter("Configuration") if c.get("Name").startswith("Release|")][0]
    libs, program = [], root.get("Name")
    for tool in release.iter("Tool"):
        if tool.get("Name") == "VCLinkerTool":
            libs = tool.get("AdditionalDependencies", "").split()
            if tool.get("OutputFile"):
                program = os.path.splitext(re.split(r"[\\/]", tool.get("OutputFile"))[-1])[0]
    sources = []
    for f in root.iter("File"):
        name = os.path.normpath(os.path.join(folder, f.get("RelativePath")))
        if not name.lower().endswith((".cpp", ".c")):
            continue
        options = []
        for c in f.iter("FileConfiguration"):
            if c.get("Name").startswith("Release|"):
                for tool in c.iter("Tool"):
                    if tool.get("TreatWChar_tAsBuiltInType") == "false":
                        options.append("/Zc:wchar_t-")
        sources.append((name, options))
    sources.append((os.path.join(ROOT, "tools", "lockit.cpp"), []))
    return program, sources, libs


def environment():
    env = dict(os.environ)
    env["INCLUDE"], env["LIB"] = INCLUDE, LIB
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


def build(project, rebuild=False):
    """Returns the path of the program, or None"""
    start = time.time()
    for folder in (BIN, INCLUDE, LIB):
        if not os.path.isdir(folder):
            print("not found: " + folder)
            return None
    name, sources, libs = read_project(project)
    out = os.path.join(ROOT, "temp", "build", name)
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
    exe = os.path.join(out, name + ".exe")
    objects = [os.path.join(out, os.path.splitext(os.path.basename(s[0]))[0] + ".obj") for s in sources]
    r = subprocess.run([os.path.join(BIN, "link.exe")] + LFLAGS + ["/OUT:" + exe, "/PDB:" + exe[:-3] + "pdb"] +
                       libs + LIBS + objects, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode != 0:
        print(r.stdout.decode("mbcs", "replace"))
        return None
    if name == "pimcx":                         # the OS design takes it from there
        os.makedirs(IMAGE, exist_ok=True)
        shutil.copy2(exe, IMAGE)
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
    p.add_argument("project", nargs="?", default=os.path.join(ROOT, "app", "mcxapp.vcproj"))
    p.add_argument("--rebuild", action="store_true", help="compile everything")
    p.add_argument("--run", nargs=argparse.REMAINDER, help="start it on the Pi")
    p.add_argument("--replay", nargs="?", const="", metavar="FILE", help="draw a recording on the Pi")
    p.add_argument("--with", dest="options", default="", help="options of the program for --replay")
    p.add_argument("--log", action="store_true", help="only fetch the log")
    a = p.parse_args()
    if a.log:
        print(fetch_log())
        return 0
    exe = build(a.project, a.rebuild)
    if exe is None:
        return 1
    if a.replay is not None:
        return replay(exe, a.replay, a.options)
    return 0 if a.run is None else run(exe, a.run)


if __name__ == "__main__":
    sys.exit(main())
