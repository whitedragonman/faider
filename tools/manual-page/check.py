"""Checks the manual (docs/MANUAL.md, and docs/index.html built from it) against Faider's source.

    python tools/manual-page/build.py
    python tools/manual-page/check.py

Every name in bold is a text of the interface; every key, number and plugin control is the source's;
every link and picture is there; the page asks nothing of another address. Prints what isn't so and
exits non-zero.
"""
import html, pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
DOCS = ROOT / "docs"
manual = (DOCS / "MANUAL.md").read_text(encoding="utf-8")
page = (DOCS / "index.html").read_text(encoding="utf-8")
read = lambda p: (ROOT / p).read_text(encoding="utf-8")
problems = []


def check(ok, what):
    if not ok:
        problems.append(what)


# ---- names: the texts in the source, as written there
source = "".join(p.read_text(encoding="utf-8", errors="replace") for d in ("ui/src", "control/src", "core/src", "hosts/src", "platform/windows/src") for p in sorted((ROOT / d).rglob("*.cpp")) + sorted((ROOT / d).rglob("*.h")))
plain = lambda s: re.sub(r"\s+", " ", s).strip().rstrip(".:…,").strip().lower()
texts = {plain(t) for t in re.findall(r'"((?:[^"\\\n]|\\.)*)"', source)}
# In bold but not Faider's: Windows', the installer's, OBS's and Discord's; and what a passage opens with.
OTHERS = {"more info", "run anyway", "custom installation", "faider console", "audio input capture", "desktop audio", "mic/auxiliary audio", "input device"}
SAID = {"your microphone", "where you listen", "programs", "apps hear your voice", "what another device plays", "plugged in later", "something not working?", "node", "filled", "hollow",
        "a level for each mix", "without a fader", "a mix and its device", "drag and drop", "its controls", "its own window", "its settings are kept", "checked first", "kept tidy", "presets",
        "keys", "latency", "the event log", "what the clock is", "changing it", "the master device unplugged", "a device that isn't there yet", "reading the page", "windows audio", "volume",
        "a reading", "meter", "3 of 5", "→ speakers", "in the tray"}
KEY = re.compile(r"(Ctrl|Shift|Alt|Esc|Up|Down|Enter|Delete|Backspace)\b")
for bold in sorted(set(re.findall(r"\*\*(.+?)\*\*", manual))):
    if bold.startswith("Version ") or KEY.match(bold):
        continue
    for part in re.split(r" / | > ", bold):
        name = plain(part)
        check(name in texts or f"{name} %1" in texts or name in OTHERS or name in SAID or name in {"+", "a", "d", "m", "s", "r"}, f"not in the interface: {part}")

# ---- the keys
tuning = read("ui/src/Tuning.cpp")
own = {"+".join(p.strip().capitalize() for p in k.split("+")) for k in re.findall(r'"(ctrl \+ [^"]+)"', tuning)}
said = set(re.findall(r"Ctrl(?:\+Shift)?\+[A-Z]\b", manual))
check(said == own, f"keys: the manual has {sorted(said)}, Faider {sorted(own)}")

# ---- the numbers on Settings > Advanced, and the plugins' controls
rows = [[c.strip() for c in line.strip("|\n").split("|")] for line in manual.splitlines() if line.startswith("|")]
num = lambda v: (str(int(float(v))) if float(v) == int(float(v)) else str(float(v))).replace("-", "−")
items = re.findall(r'\{Tune::\w+, "\w+", \w+, NEEDS_TRANS\("([^"]+)"\), "([^"]*)", ([-\d.]+), ([-\d.]+), ([-\d.]+), ([-\d.]+)\}', tuning)
check(len(items) >= 20, "Tuning.cpp isn't read as it was")
for label, _, low, high, _, usual in items:
    check(any(len(r) == 5 and r[1] == label and r[3].startswith(f"{num(low)} to {num(high)}") and r[4].startswith(num(usual)) for r in rows), f"Settings > Advanced: {label} {low} to {high}, {usual}")
part = manual.split("\n## Plugin controls\n", 1)[1].split("\n## ", 1)[0]
params = {html.unescape(n) for f in sorted((ROOT / "core/src/modifiers").glob("*.cpp")) for n in re.findall(r'(?:param|toggle|choice|reading|meter|output)\(\s*\w+,\s*"([^"]+)"', f.read_text(encoding="utf-8"))}
params |= {t for t in re.findall(r'"([A-Z][^"\\]*)"', "".join(p.read_text(encoding="utf-8") for p in (ROOT / "core/src/modifiers").glob("*.cpp")))}
for line in part.splitlines():
    m = re.match(r"\| ([^|]+?) \|", line)
    if m and m.group(1) not in ("Control", "---"):
        check(m.group(1) in params, f"no plugin has a control {m.group(1)}")
for name in sorted({n for n in re.findall(r'"([A-Z][\w /-]+)", "Faider", FAIDER_VERSION', "".join(p.read_text(encoding="utf-8") for p in (ROOT / "core/src/modifiers").glob("*.cpp")))}):
    check(f"### {name} controls" in part, f"no controls listed for {name}")

# ---- every page of Settings
views = read("ui/src/Views.cpp")
chapter = manual.split("\n## Settings\n", 1)[1].split("\n## ", 1)[0]
for title in re.findall(r'settingsPanel_\.addPage\([^,]+, "\w+", TRANS\("([^"]+)"\)', views):
    check(re.search(rf"^### {re.escape(title)}( page)?$", chapter, flags=re.M), f"Settings > {title} has no section")

# ---- the page: links, pictures, nothing from elsewhere, the version
ids = set(re.findall(r'\bid="([^"]+)"', page))
for a in sorted(set(re.findall(r'href="#([^"]+)"', page))):
    check(a in ids, f"link to nowhere: #{a}")
for f in sorted(set(re.findall(r'(?:src|href|data-shot)="((?:images|assets)/[^"?]+)', page))):
    check((DOCS / f).exists(), f"missing file: {f}")
for f in sorted((DOCS / "images").glob("*.webp")):
    check(f"images/{f.name}" in page, f"picture nobody shows: {f.name}")
check(not re.search(r'<(?:script|img|source)[^>]+src="(?:https?:)?//|<link[^>]+href="(?:https?:)?//|@import|url\((?:https?:)?//', page + (DOCS / "assets/site.css").read_text(encoding="utf-8")), "the page loads something from another address")
version = re.search(r"project\(\w+ VERSION ([\d.]+)", read("CMakeLists.txt")).group(1)
check(f"Version {version}" in page, f"the page isn't built for {version}: run build.py")
check("ASIO is a registered trademark of Steinberg Media Technologies GmbH." in manual and "images/asio-compatible.png" in manual, "the ASIO logo and trademark line")

for p in problems:
    print(p)
print(f"{'FAIL' if problems else 'PASS'} manual: {len(problems)} problem(s)")
sys.exit(1 if problems else 0)
