"""Builds docs/index.html, the whole website as one page: the home view (home.html), the manual
(docs/MANUAL.md) and the credits (docs/CREDITS.md), swapped in place. The manual: its chapters in a
<template> per language, search, the channel strip as a map, screenshots that open full size, the
setup guides' steps as checklists. manual.html and CREDITS.html forward to
the page. Built the way the earlier Faider's site was (faider-legacy, tools/manual-page).

    pip install markdown
    python tools/manual-page/build.py

A missing image or a link to nowhere is printed and makes it exit non-zero (the page is still
written, so the difference can be seen).
"""
import re, sys, html, json, pathlib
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
           "Nothing matches. Try another word.", "The channel strip. Click a part.", "Language", "Enlarge"],
}

# Chapters whose sections are listed under them in the contents.
LISTED = {"the-desk", "setup-guides", "problems"}
# The chapter whose sections fold open (each a problem and its answer).
TROUBLE = "problems"

shots_store = {}   # image path (as the page uses it) -> URL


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
    if len(plain) <= 44 and re.search(r"[A-Z]", plain) and not re.search(r"[a-zß-ÿ]", plain):
        return f'<span class="key">{t}</span>'
    return f"<strong>{t}</strong>"


def shots(m):
    figs = ""
    for alt, srcpath in re.findall(r'<img alt="([^"]*)" src="([^"]+)"\s*/?>', m.group(0)):
        alt = html.unescape(alt)   # (markdown escaped it already; escaped once below)
        path = re.sub(r"^(\.\./)+", "", srcpath)
        if not (DOCS / path).exists():
            problem(f"missing image: {path}")
        shots_store[path] = path
        figs += (f'<figure class="shot"><button type="button" class="shot-open" aria-label="{html.escape(alt)}">'
                 f'<img data-shot="{html.escape(path)}" alt="{html.escape(alt)}" loading="lazy"></button><figcaption>{html.escape(alt)}</figcaption></figure>')
    return f'<div class="shots">{figs}</div>'


def flow(mermaid):
    """A mermaid flowchart of the desk's columns, drawn as the page's own row of blocks."""
    labels = dict(re.findall(r"(\w)\[([^\]]+)\]", html.unescape(mermaid)))
    order = [("S", "dev"), ("C", ""), ("B", "bus"), ("O", "out"), ("D", "dev")]
    items = "".join(f'<li class="{cls}"><b>{html.escape(labels[k])}</b></li>' for k, cls in order if k in labels)
    return f'<figure class="diagram flow"><ol class="flow-row">{items}</ol></figure>'


def convert(text):
    text = text.replace("{version}", VERSION)
    head, body = text.split("\n## ", 1)
    body = "## " + body
    title = re.search(r"^# (.+)$", head, flags=re.M).group(1)
    version = re.search(r"^\*\*(.+)\*\*\s*$", head, flags=re.M)
    paras = [p.strip() for p in re.split(r"\n\s*\n", head) if p.strip() and not p.startswith(("#", "**", "---", "["))]
    md = markdown.Markdown(extensions=["tables", "toc", "fenced_code", "sane_lists"])
    out = md.convert(body)
    for b in re.findall(r"<pre><code[^>]*>.*?</code></pre>", out, flags=re.S):
        out = out.replace(b, flow(b) if "flowchart" in b else b)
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
    for n, i in enumerate(range(1, len(parts), 2), start=1):
        h2, content = parts[i], parts[i + 1]
        sid = re.search(r'id="([^"]+)"', h2).group(1)
        name = re.sub(r"<[^>]+>", "", h2)
        num = str(n)
        subs = re.findall(r'<h3 id="([^"]+)">(.*?)</h3>', content)
        if sid == TROUBLE:   # each problem folds open
            chunks = re.split(r'(<h3 id="[^"]+">.*?</h3>)', content)
            content = chunks[0]
            for j in range(1, len(chunks), 2):
                hid = re.search(r'id="([^"]+)"', chunks[j]).group(1)
                htxt = re.sub(r"<[^>]+>", "", chunks[j])
                content += f'<details class="trouble" id="{hid}"><summary>{htxt}</summary><div class="trouble-body">{chunks[j + 1]}</div></details>'
        sections.append(f'<section class="chapter" id="{sid}"><header class="chapter-head"><span class="chapter-num">{num}</span><h2>{name}</h2></header>{content}</section>')
        sub_html = "".join(f'<li><a href="#{a}">{re.sub(r"<[^>]+>", "", b)}</a></li>' for a, b in subs) if sid in LISTED else ""
        toc.append(f'<li><a href="#{sid}"><span class="toc-num">{num}</span>{name}</a>' + (f'<ul class="toc-sub">{sub_html}</ul>' if sub_html else "") + "</li>")
    return "\n".join(sections), "\n".join(toc)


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
    sections, toc = chapters(out)
    hero_json = html.escape(json.dumps({**{k: v for k, v in hero.items() if k != "intro"}, "chrome": CHROME.get(code, CHROME["en"])}, ensure_ascii=False), quote=True)
    templates.append(f'<template id="lang-{code}" data-hero="{hero_json}"><div data-part="intro">{hero["intro"]}</div><nav data-part="toc">{toc}</nav><div data-part="main">{sections}</div></template>')
    names[code] = native
    built.append(code)

# The strip map: each part of a strip, top to bottom, its share of the height, and where it's described.
strip_parts = [("NAME", 30, "the-strip-menu", "name"), ("SOURCE", 30, "the-desk", "header"), ("PLUGINS", 64, "plugins", "fx"),
               ("PAN", 26, "strips", "pan"), ("METER", 190, "meters", "meter"), ("FADER", 40, "strips", "fader"),
               ("M S R", 26, "strips", "keys"), ("MIXES", 44, "routes", "route")]
for _, _, a, _ in strip_parts:
    if a not in en_set:
        problem(f"strip map: no heading {a}")
strip = "".join(f'<a class="strip-sec s-{c}" href="#{a}" style="flex:{h}"><span>{n}</span></a>' for n, h, a, c in strip_parts)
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
