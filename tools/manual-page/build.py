"""Builds docs/index.html, the whole website as one page: the home view (home.html), the manual
(docs/MANUAL.md) and the credits (docs/CREDITS.md), swapped in place. The manual: its chapters in a
<template> per language, the contents as a desk of strips, each section as a plugin's card, search,
the channel strip as a map, screenshots that open full size (numbered where docs/images/marks.json has
points for them: the list after the picture says what each is), the setup guides' steps as checklists. manual.html and CREDITS.html forward to
the page. Built the way the earlier Faider's site was (faider-legacy, tools/manual-page).

    pip install markdown
    python tools/manual-page/build.py

A missing image or a link to nowhere is printed and makes it exit non-zero (the page is still
written, so the difference can be seen).
"""
import re, sys, html, json, hashlib, pathlib
import markdown

ROOT = pathlib.Path(__file__).resolve().parents[2]
DOCS = ROOT / "docs"
problems = []   # what's wrong, printed as found; any makes the build fail
# The project's version (CMakeLists.txt: project(... VERSION x.y.z ...)), put where the manual says {version}
VERSION = re.search(r"project\s*\(\s*\w+\s+VERSION\s+([\d.]+)", (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")).group(1)


def problem(text):
    print(text)
    problems.append(text)


# The manual's languages (more as they're translated: the picker shows when there are two).
LANGS = [("en", "English", "MANUAL.md")]

# The page's own words (search, contents, captions) in each language.
CHROME = {
    "en": ["Search the manual", "e.g. OBS, crackle, hotkey", "Contents", "{n} chapters match", "1 chapter matches",
           "Nothing matches. Try another word.", "An input's strip. Press a part.", "Language", "Enlarge", "Guides", "Reference"],
}

# Chapters whose sections are listed under them in the contents.
LISTED = {"the-desk", "sources", "plugins", "settings", "setup-guides", "problems"}
# Chapters to look things up in: under Mixes on the contents desk (the others, to read, under Inputs).
LOOK_UP = {"settings", "plugin-controls", "keyboard-and-mouse", "files", "problems", "remove-faider", "whats-new", "whats-new-since-the-earlier-faider", "extensions"}
# The chapter whose sections fold open (each a problem and its answer).
TROUBLE = "problems"

shots_store = {}   # image path (as the page uses it) -> URL
# The numbered points on the pictures (per cent from the left and the top), as tools/manual-page's pictures were taken.
MARKS = json.loads((DOCS / "images/marks.json").read_text(encoding="utf-8")) if (DOCS / "images/marks.json").exists() else {}


def size(path):
    """A picture's width and height (WebP or PNG), so the page keeps its place while it loads."""
    b = path.read_bytes()[:40]
    if b[:8] == b"\x89PNG\r\n\x1a\n":
        return int.from_bytes(b[16:20], "big"), int.from_bytes(b[20:24], "big")
    if b[12:16] == b"VP8 ":
        return int.from_bytes(b[26:28], "little") & 0x3FFF, int.from_bytes(b[28:30], "little") & 0x3FFF
    if b[12:16] == b"VP8L":
        n = int.from_bytes(b[21:25], "little")
        return (n & 0x3FFF) + 1, (n >> 14 & 0x3FFF) + 1
    return int.from_bytes(b[24:27], "little") + 1, int.from_bytes(b[27:30], "little") + 1


def strong(m):
    t = m.group(1)
    plain = re.sub(r"<[^>]+>", "", t)
    if re.match(r"^(Ctrl|Shift|Alt|Esc)\b", plain):
        parts = re.split(r"(\s*/\s*|\s+\(|\))", plain)
        res = ""
        for p in parts:
            if not p:
                continue
            if re.fullmatch(r"\s*/\s*|\s+\(|\)", p):
                res += html.escape(p)
            else:
                res += '<span class="combo">' + "+".join(f"<kbd>{html.escape(k.strip())}</kbd>" for k in p.split("+") if k.strip()) + "</span>"
        return res
    if plain.rstrip(".") not in ("ASIO", "EQ", "VB-CABLE") and len(plain) <= 44 and re.search(r"[A-Z]", plain) and not re.search(r"[a-zß-ÿ]", plain):
        return f'<span class="key">{t}</span>'
    return f"<strong>{t}</strong>"


def shots(m):
    figs = ""
    for alt, srcpath in re.findall(r'<img alt="([^"]*)" src="([^"]+)"\s*/?>', m.group(0)):
        alt = html.unescape(alt)   # (markdown escaped it already; escaped once below)
        path = re.sub(r"^(\.\./)+", "", srcpath)
        if not (DOCS / path).exists():
            problem(f"missing image: {path}")
            continue
        shots_store[path] = path
        name = pathlib.PurePath(path).name
        wide, high = size(DOCS / path)
        points = MARKS.get(name, {}).get("marks", [])
        shown = MARKS.get(name, {}).get("cssWidth", wide)   # (its size on the desk: never drawn larger)
        marks = "".join(f'<i class="mark" style="left:{x:.2f}%;top:{y:.2f}%">{n}</i>' for n, (x, y) in enumerate(points, 1))
        small = " small" if shown < 480 else ""
        figs += (f'<figure class="shot{small}{" numbered" if points else ""}" style="--w:{shown}px"><button type="button" class="shot-open" aria-label="{html.escape(alt)}">'
                 f'<img data-shot="{html.escape(path)}" alt="{html.escape(alt)}" width="{wide}" height="{high}" loading="lazy">{marks}</button><figcaption>{html.escape(alt)}</figcaption></figure>')
    return f'<div class="shots">{figs}</div>'


def convert(text):
    text = text.replace("{version}", VERSION)
    head, body = text.split("\n## ", 1)
    body = "## " + body
    title = re.search(r"^# (.+)$", head, flags=re.M).group(1)
    version = re.search(r"^\*\*(.+)\*\*\s*$", head, flags=re.M)
    paras = [p.strip() for p in re.split(r"\n\s*\n", head) if p.strip() and not p.startswith(("#", "**", "---", "["))]
    md = markdown.Markdown(extensions=["tables", "toc", "fenced_code", "sane_lists"])
    out = md.convert(body)
    out = re.sub(r"<strong>(.*?)</strong>", strong, out)
    out = re.sub(r"<p>\s*<img [^>]+>(?:\s*<img [^>]+>)*\s*</p>", shots, out)   # (one way to match each run of images)
    out = out.replace("<table>", '<div class="table-wrap"><table>').replace("</table>", "</table></div>")
    out = out.replace("<blockquote>", '<aside class="note">').replace("</blockquote>", "</aside>").replace("<hr />", "")
    # Links into the repository, from the site.
    out = re.sub(r'href="(?!https?:|#|mailto:)([^"]+)"', lambda m: f'href="https://github.com/whitedragonman/faider/blob/main/docs/{m.group(1)}"', out)
    short = re.sub(r"^Faider\s*[:\-–—]?\s*", "", title).strip() or title
    hero = {"title": short, "version": version.group(1) if version else "", "intro": markdown.markdown(paras[0]) if paras else ""}
    return out, hero


def headings(out):
    return re.findall(r'<h([23]) id="([^"]+)">', out)


def chapters(out):
    parts = re.split(r'(<h2 id="[^"]+">.*?</h2>)', out)
    sections, toc = [], []
    for i in range(1, len(parts), 2):
        h2, content = parts[i], parts[i + 1]
        sid = re.search(r'id="([^"]+)"', h2).group(1)
        name = re.sub(r"<[^>]+>", "", h2)
        subs = re.findall(r'<h3 id="([^"]+)">(.*?)</h3>', content)
        # Each section a plugin's card, its switch in (open); a problem's is out until it's pressed.
        chunks = re.split(r'(<h3 id="[^"]+">.*?</h3>)', content)
        content = f'<div class="lead">{chunks[0]}</div>' if chunks[0].strip() else ""
        for j in range(1, len(chunks), 2):
            hid = re.search(r'id="([^"]+)"', chunks[j]).group(1)
            htxt = re.sub(r"<[^>]+>", "", chunks[j])
            content += (f'<details class="card" id="{hid}"{"" if sid == TROUBLE else " open"}><summary><h3>{htxt}</h3><span class="in" aria-hidden="true"></span></summary>'
                        f'<div class="card-body">{chunks[j + 1]}</div></details>')
        sections.append(f'<section class="chapter" id="{sid}"><header class="chapter-head"><h2>{name}</h2></header>{content}</section>')
        sub_html = "".join(f'<li><a href="#{a}">{re.sub(r"<[^>]+>", "", b)}</a></li>' for a, b in subs) if sid in LISTED else ""
        toc.append(f'<li><a href="#{sid}"><span class="node"></span>{name}</a>' + (f'<ul class="toc-sub">{sub_html}</ul>' if sub_html else "") + "</li>")
    return "\n".join(sections), "\n".join(toc)


def desk(out, words):
    """The contents as the desk: a strip a chapter (its name on its colour, its sections as plugins)."""
    parts = re.split(r'<h2 id="([^"]+)">(.*?)</h2>', out)
    groups = {False: "", True: ""}
    for n, i in enumerate(range(1, len(parts), 3)):
        sid, name, content = parts[i], re.sub(r"<[^>]+>", "", parts[i + 1]), parts[i + 2]
        subs = [(a, re.sub(r"<[^>]+>", "", b)) for a, b in re.findall(r'<h3 id="([^"]+)">(.*?)</h3>', content)]
        rows = "".join(f'<li><a href="#{a}">{b}</a></li>' for a, b in subs)
        groups[sid in LOOK_UP] += (f'<section class="d-strip c{n % 8}" data-of="{sid}"><a class="d-name" href="#{sid}">{name}</a>'
                                   + (f"<ul>{rows}</ul>" if rows else "") + '<span class="d-send" aria-hidden="true"></span></section>')
    return "".join(f'<div class="d-group {cls}"><h2>{words[k]}</h2><div class="d-strips">{groups[up]}</div></div>' for up, cls, k in ((False, "inputs", 9), (True, "mixes", 10)))


en_out, en_hero = convert((DOCS / LANGS[0][2]).read_text(encoding="utf-8"))
en_ids = headings(en_out)
en_set = {i for _, i in en_ids}
bad = sorted(set(re.findall(r'href="#([^"]+)"', en_out)) - en_set)
if bad:
    problem(f"en: links to nowhere: {bad[:8]}")
templates, names, built = [], {}, []
for code, native, rel in LANGS:
    path = DOCS / rel
    if not path.exists():
        problem(f"missing translation: {rel}")
        continue
    if code == "en":
        out, hero = en_out, en_hero
    else:
        out, hero = convert(path.read_text(encoding="utf-8"))
        ids = headings(out)
        if [l for l, _ in ids] != [l for l, _ in en_ids]:
            problem(f"SKIP {code}: headings differ ({len(ids)} vs {len(en_ids)})")
            continue
        it = iter(en_ids)   # every heading takes the English one's id, so links land
        out = re.sub(r'<h([23]) id="[^"]+">', lambda m: f'<h{m.group(1)} id="{next(it)[1]}">', out)
    contents = desk(out, CHROME.get(code, CHROME["en"]))
    sections, toc = chapters(out)
    hero_json = html.escape(json.dumps({**{k: v for k, v in hero.items() if k != "intro"}, "chrome": CHROME.get(code, CHROME["en"])}, ensure_ascii=False), quote=True)
    templates.append(f'<template id="lang-{code}" data-hero="{hero_json}"><div data-part="intro">{hero["intro"]}</div><nav data-part="toc">{toc}</nav><div data-part="desk">{contents}</div><div data-part="main">{sections}</div></template>')
    names[code] = native
    built.append(code)

# The strip map: an input's strip as it is on the desk, each part a link to where it's described.
strip = """<a class="s-name" href="#the-strip-menu">Voice</a>
<a href="#sources"><small>Source</small>Mic</a>
<a href="#plugins"><small>Plugins</small><span class="slot">Gate</span><span class="slot">Compressor</span><span class="slot">EQ</span></a>
<div class="level"><a href="#an-inputs-strip"><small>Fader</small><div class="fade"></div></a><a href="#meters"><small>Meter</small><div class="meter"><i></i><i></i></div></a></div>
<a class="keys" href="#an-inputs-strip"><span>M</span><span>S</span><span>R</span></a>
<a href="#routes"><small>Mixes</small><div class="send" style="--m:#e9e4d6">Stream</div><div class="send" style="--m:#86d3c0">Headset mix</div></a>"""
for a in re.findall(r'href="#([^"]+)"', strip):
    if a not in en_set:
        problem(f"strip map: no heading {a}")
# Every numbered picture has a list after it, an item a number.
for name, m in MARKS.items():
    at = en_out.find(f'data-shot="images/{name}"')
    if at < 0 or not m["marks"]:
        if at < 0:
            problem(f"marks.json: {name} isn't in the manual")
        continue
    after = re.match(r"(?:(?!<h[23]|<ol|<table).)*?<ol>(.*?)</ol>", en_out[at:], flags=re.S)
    items = len(re.findall(r"<li>", after.group(1))) if after else 0
    if items != len(m["marks"]):
        problem(f"{name}: {len(m['marks'])} numbers, {items} in the list after it")
options = "".join(f'<option value="{c}">{html.escape(names[c])}</option>' for c in built)
# The credits view: CREDITS.md, its links into the repository pointed at GitHub
REPO = "https://github.com/whitedragonman/faider/blob/main/"
credits = markdown.markdown((DOCS / "CREDITS.md").read_text(encoding="utf-8"), extensions=["tables", "sane_lists"])
credits = re.sub(r'href="\.\./([^"]+)"', lambda m: f'href="{REPO}{m.group(1)}"', credits)
credits = re.sub(r'href="(?!https?:|#|mailto:)([^"]+)"', lambda m: f'href="{REPO}docs/{m.group(1)}"', credits)

here = pathlib.Path(__file__).parent
page = ((here / "template.html").read_text(encoding="utf-8")
        .replace("{{HOME}}", (here / "home.html").read_text(encoding="utf-8")).replace("{{CREDITS}}", credits)
        .replace("{{STRIP}}", strip).replace("{{LANG_OPTIONS}}", options).replace("{{TEMPLATES}}", "\n".join(templates))
        .replace("{{CSS}}", hashlib.sha1((DOCS / "assets/site.css").read_bytes().replace(b"\r\n", b"\n")).hexdigest()[:8])
        .replace("{{SHOTS}}", json.dumps(shots_store)))
for img in re.findall(r'src="(images/[^"]+)"', (here / "home.html").read_text(encoding="utf-8")):
    if not (DOCS / img).exists():
        problem(f"home: missing image {img}")
(DOCS / "index.html").write_text(page, encoding="utf-8", newline="\n")


# The old addresses lead into the one page (a language or chapter in them is kept).
def forward(name, view):
    (DOCS / name).write_text(
        '<!doctype html>\n<meta charset="utf-8">\n<title>Faider</title>\n'
        f'<meta http-equiv="refresh" content="0; url=./#{view}">\n'
        f"<script>location.replace('./' + location.search + (location.hash || '#{view}'));</script>\n",
        encoding="utf-8", newline="\n")


forward("manual.html", "manual")
forward("CREDITS.html", "credits")
print(len(page) // 1024, "KB;", "languages:", ", ".join(built))
if problems:
    print(f"{len(problems)} problem(s): fix them and build again")
    sys.exit(1)
