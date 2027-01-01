#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 yung-megafone
"""Build the P25 apps' manual (PDF) from their Markdown documents, in the look of the OpenTYT manual.

  release/make_manual.py [--dark] [--out FILE.pdf] [--html-only]

The documents are joined into one HTML book (cover, contents, a chapter each), then printed with Qt WebEngine. Needs
the Python packages markdown and PySide6. From OpenTYT's tools/make_manual.py, by the same author.

--dark maps each colour of the light theme to one chosen for a dark page. Screenshots are left as they are.
"""
import argparse
import datetime
import html
import os
import re
import sys
import urllib.parse

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
TEST = re.search(r'kP25Release = "test (\d+)"', open(os.path.join(ROOT, "common/p25_release.hpp")).read()).group(1)

MARK_TOP = "TEST VERSION %s // RECEIVE ONLY" % TEST
MARK_LINE = "Experimental software"

# (part, document, chapter title shown in the contents; None = the document's own first heading)
BOOK = [
    ("Start", "docs/p25/README.md", "Overview"),
    ("Start", "docs/p25/GETTING_STARTED.md", None),
    ("The apps", "apps/p25_voice/README.md", None),
    ("The apps", "apps/p25_trunk/README.md", None),
    ("The apps", "apps/p25_trunk2/README.md", None),
    ("The apps", "apps/p25_p2_keyed/README.md", None),
    ("Testing and legal", "docs/p25/TESTING.md", None),
    ("Testing and legal", "docs/p25/LEGAL.md", None),
]

# For a new edition put its version first here. The PDF is named after it.
SPEC = {
    "chapters": BOOK,
    "title": "P25 apps",
    "subtitle": "P25 Phase 1 and Phase 2 receivers for the HackRF One with PortaPack, Mayhem v3.0.0",
    "history": [
        ("1.1", "1 January 2027", "Test version 2: P25 Trunk 2, P25 P2 Keyed, and keys in P25 Trunk"),
        ("1.0", "1 January 2027", "First edition, for test version 1"),
    ],
}
SPEC["version"] = SPEC["history"][0][0]
FILE = "P25-Manual-v%s" % SPEC["version"]

CSS = r"""
@page {
  size: letter;
  margin: 0.95in 0.8in 0.95in 0.8in;
  @top-center { content: "@@TOP@@"; font: 700 8pt "DejaVu Sans", sans-serif;
                color: #8a1c1c; letter-spacing: 0.08em; }
  @bottom-center { content: "@@TOP@@  ·  @@LINE@@";
                   font: 700 7.5pt "DejaVu Sans", sans-serif; color: #8a1c1c; white-space: nowrap; width: 5.6in; }
  @bottom-right { content: counter(page); font: 8pt "DejaVu Sans", sans-serif; color: #555; }
}
@page cover { @bottom-right { content: none; } }
html { font: 10pt/1.45 "DejaVu Serif", "Liberation Serif", serif; color: #1d1d1f; }
body { margin: 0; }
h1, h2, h3, h4, h5 { font-family: "DejaVu Sans", "Liberation Sans", sans-serif; color: #12324f; line-height: 1.2;
                     break-after: avoid; }
h1 { font-size: 21pt; margin: 0 0 0.6em; padding-bottom: 0.25em; border-bottom: 2px solid #12324f; }
h2 { font-size: 14pt; margin: 1.15em 0 0.4em; }
h3 { font-size: 11.5pt; margin: 1.2em 0 0.4em; }
h4, h5 { font-size: 10.5pt; margin: 1em 0 0.3em; }
p, li { orphans: 3; widows: 3; }
a { color: #1a5fa8; text-decoration: none; }
code { font: 8.6pt "DejaVu Sans Mono", monospace; background: #f1f3f5; padding: 0 2px; border-radius: 2px; }
pre { font: 8.2pt/1.35 "DejaVu Sans Mono", monospace; background: #f5f6f8; border: 1px solid #dde1e6;
      border-radius: 3px; padding: 6px 8px; white-space: pre-wrap; word-break: break-word; break-inside: avoid; }
pre code { background: none; padding: 0; font-size: inherit; }
table { border-collapse: collapse; width: 100%; margin: 0.6em 0 1em; font-size: 8.8pt; break-inside: auto; }
th, td { border: 1px solid #cfd5dc; padding: 2px 6px; vertical-align: top; text-align: left; }
th { background: #e8edf2; font-family: "DejaVu Sans", sans-serif; }
tr { break-inside: avoid; }
td img { max-width: 100%; }
img { max-width: 100%; height: auto; }
p > img:only-child { display: block; margin: 0.6em auto; max-height: 4.2in; border: 1px solid #d0d4d8; }
blockquote { margin: 0.8em 0; padding: 0.4em 0.9em; border-left: 4px solid #9aa7b4; background: #f6f8fa;
             break-inside: avoid; }
blockquote.alert { border-left-color: #1a5fa8; background: #eef4fb; }
blockquote.alert-warning { border-left-color: #b26a00; background: #fff6e5; }
blockquote.alert-caution, blockquote.alert-important { border-left-color: #a12222; background: #fdeeee; }
blockquote.alert-tip { border-left-color: #2e7d32; background: #edf7ee; }
.alert-title { font: 700 8.5pt "DejaVu Sans", sans-serif; text-transform: uppercase; letter-spacing: 0.06em;
               margin-bottom: 0.2em; }
.chapter { break-before: page; }
.source { font: 7.5pt "DejaVu Sans Mono", monospace; color: #8a97a5; margin: -0.4em 0 1.2em; }
/* cover */
/* min-height, not height: a fixed height let a long version history spill out of the box and print over
   the contents page; now the cover grows instead, and the contents still starts on its own page */
.cover { page: cover; min-height: 9.0in; display: flex; flex-direction: column; break-after: page; }
.cover .mark { border: 2px solid #8a1c1c; color: #8a1c1c; padding: 10px 14px; font-family: "DejaVu Sans",
               sans-serif; }
.cover .mark .l1 { font-size: 10pt; font-weight: 700; }
.cover .mark .l2 { font-size: 15pt; font-weight: 800; letter-spacing: 0.06em; margin: 2px 0; }
.cover .mark .l3 { font-size: 9.5pt; }
.cover .shots { margin: 0.35in 0 0.2in; }
.cover .shots img { width: 2.1in; margin-right: 0.25in; border: 1px solid #d0d4d8; }
.cover h1.title { border: none; font-size: 34pt; margin: 0.1in 0 0; }
.cover .subtitle { font: 14pt "DejaVu Sans", sans-serif; color: #4a5a6a; margin-top: 0.08in; }
.cover .wip { display: inline-block; margin-top: 0.25in; font: 700 9pt "DejaVu Sans", sans-serif; color: #fff;
              background: #b26a00; padding: 4px 10px; border-radius: 3px; letter-spacing: 0.08em; }
.cover .meta { margin-top: auto; font: 9pt "DejaVu Sans", sans-serif; color: #4a5a6a; }
.cover .meta table { width: auto; font-size: 8.5pt; }
.cover .meta td { border: none; padding: 1px 12px 1px 0; }
.cover .ref { margin-top: 0.2in; }
.cover .ref table { font-size: 8pt; }
.cover .hist td:nth-child(2) { white-space: nowrap; }  /* a date on one line keeps each edition one row shorter */
/* contents */
.toc { break-before: page; }
.toc h1 { margin-bottom: 0.8em; }
.toc .tpart { font: 700 10pt "DejaVu Sans", sans-serif; color: #8a97a5; text-transform: uppercase;
              letter-spacing: 0.12em; margin: 1.1em 0 0.3em; }
.toc ol { list-style: none; padding-left: 0; margin: 0; }
.toc li.ch { font: 700 10.5pt "DejaVu Sans", sans-serif; margin: 0.35em 0 0.1em; }
.toc li.ch .n { display: inline-block; width: 2.2em; color: #8a97a5; }
.toc ul.sec { list-style: none; padding-left: 2.2em; margin: 0 0 0.2em; font: 9pt "DejaVu Serif", serif;
              columns: 2; column-gap: 2em; }
.toc ul.sec li { break-inside: avoid; }
"""


CSS = CSS.replace("@@TOP@@", MARK_TOP).replace("@@LINE@@", MARK_LINE)

# The dark theme: every colour the light CSS uses, mapped to its dark counterpart (not inverted). One regex pass
# over the CSS, so a colour put in is never matched again. Contrast against the page (#14171c): body text 12.6:1,
# headings 8:1, links 7:1, muted text 4.9:1.
DARK_PAGE = "#14171c"
DARK_MAP = {
    # text
    "#1d1d1f": "#d8dbe0", "#4a5a6a": "#a7b0ba", "#8a97a5": "#808a95", "#555": "#8b939c",
    # accents, brightened for a dark page
    "#12324f": "#8fc1ee", "#1a5fa8": "#72b2ea", "#8a1c1c": "#e5848f", "#b26a00": "#f5a524",
    "#a12222": "#e5848f", "#2e7d32": "#72c477",
    # surfaces: code, preformatted, table heads, quotes and the four alert tints
    "#f1f3f5": "#252b33", "#f5f6f8": "#0e1116", "#e8edf2": "#222830", "#f6f8fa": "#1b2026",
    "#eef4fb": "#152230", "#fff6e5": "#2a2210", "#fdeeee": "#2c191c", "#edf7ee": "#14251a",
    # borders
    "#dde1e6": "#2b323a", "#cfd5dc": "#323a43", "#d0d4d8": "#323a43", "#9aa7b4": "#3d4853",
}
DARK_EXTRA = """
/* dark theme: the page itself, and what the colour map cannot express */
@page { background: %(page)s; }
html, body { background: %(page)s; }
/* the amber version pill keeps dark lettering: white on bright amber would be too faint */
.cover .wip { color: #14171c; }
/* the cover marking and the version history on a slightly raised panel, as in the brand artwork */
.cover .mark { background: #1a1015; }
/* screenshots: a light frame would glare, so a dark one */
p > img:only-child { border-color: #323a43; }
""" % {"page": DARK_PAGE}


def dark_css(css):
    """The dark variant of the light CSS."""
    out = re.sub(r"#[0-9a-fA-F]{6}\b|#[0-9a-fA-F]{3}\b", lambda m: DARK_MAP.get(m.group(0).lower(), m.group(0)), css)
    return out + DARK_EXTRA


def slug(text):
    text = re.sub(r"<[^>]+>", "", text)
    text = html.unescape(text).lower()
    text = re.sub(r"[^\w\s-]", "", text)
    return re.sub(r"[\s_-]+", "-", text).strip("-")


def strip_marking(md):
    """The document's own marking block (the first blockquote) and the README's badge rows."""
    md = re.sub(r"\A(>[^\n]*\n)+\n?", lambda m: "" if "TEST VERSION" in m.group(0) else m.group(0), md)
    md = re.sub(r"^\[!\[[^\n]*\n", "", md, flags=re.M)
    return md


def alerts(md):
    """GitHub alerts (> [!WARNING]) to a marked blockquote the CSS colours."""
    def rep(m):
        kind = m.group(1).lower()
        return '> <span class="alert-title">%s</span>\n>' % kind.capitalize() + "\x00" + kind + "\x00"
    return re.sub(r"^> \[!(NOTE|TIP|IMPORTANT|WARNING|CAUTION)\]\s*$", rep, md, flags=re.M)


def render(path, chap, chapters_by_path):
    import markdown
    src = open(os.path.join(ROOT, path), encoding="utf-8").read()
    src = alerts(strip_marking(src))
    # the document's own contents list: the book has one
    src = re.sub(r"^## Contents\s*\n.*?(?=^## )", "", src, flags=re.M | re.S)
    body = markdown.markdown(src, extensions=["tables", "fenced_code", "sane_lists", "md_in_html"],
                             output_format="html5")
    # alert blockquotes: the kind was left as \0kind\0 in the first paragraph
    def bq(m):
        inner = m.group(1)
        k = re.search(r"\x00(\w+)\x00", inner)
        if not k:
            return m.group(0)
        inner = inner.replace(k.group(0), "")
        return '<blockquote class="alert alert-%s">%s</blockquote>' % (k.group(1), inner)
    body = re.sub(r"<blockquote>(.*?)</blockquote>", bq, body, flags=re.S)
    body = body.replace("\x00", "")

    # heading ids, unique across the book; the chapter's own h1 gets the chapter id
    heads = []
    seen = set()

    def hid(m):
        level, attrs, text = int(m.group(1)), m.group(2), m.group(3)
        base = chap if (level == 1 and not heads) else "%s--%s" % (chap, slug(text))
        h = base
        i = 2
        while h in seen:
            h = "%s-%d" % (base, i)
            i += 1
        seen.add(h)
        heads.append((level, h, re.sub(r"<[^>]+>", "", text)))
        return '<h%d id="%s"%s>%s</h%d>' % (level, h, attrs, text, level)
    body = re.sub(r"<h([1-6])((?:\s[^>]*)?)>(.*?)</h\1>", hid, body, flags=re.S)
    local = {slug(t): h for (_, h, t) in heads}

    docdir = os.path.dirname(os.path.join(ROOT, path))

    def src_fix(m):
        url = m.group(2)
        if re.match(r"^[a-z]+:", url):
            return m.group(0)
        # a path written URL-encoded (README's "Primary%20lockup%402x.png") is looked up decoded
        f = os.path.normpath(os.path.join(docdir, urllib.parse.unquote(url)))
        return '%s="file://%s"' % (m.group(1), urllib.parse.quote(f)) if os.path.exists(f) else m.group(0)
    body = re.sub(r'(src)="([^"]+)"', src_fix, body)
    # remote images (badges) are not fetched
    body = re.sub(r'<img[^>]+src="https?://[^"]+"[^>]*>', "", body)

    def href_fix(m):
        url = m.group(1)
        if url.startswith("#"):
            return 'href="#%s"' % local.get(url[1:], chap)
        if re.match(r"^(https?|mailto):", url):
            return m.group(0)
        target, _, frag = url.partition("#")
        f = os.path.relpath(os.path.normpath(os.path.join(docdir, target)), ROOT) if target else path
        if f in chapters_by_path:
            c = chapters_by_path[f]
            return 'href="#%s"' % (("%s--%s" % (c, frag)) if frag else c)
        return 'data-file="%s"' % html.escape(f)  # a file of the repository: plain text in print
    body = re.sub(r'href="([^"]*)"', href_fix, body)
    return body, heads


def build_html(spec, dark=False):
    chapters = spec["chapters"]
    chapters_by_path = {p: "ch%02d" % (i + 1) for i, (_, p, _) in enumerate(chapters)}
    parts, order = {}, []
    out_ch = []
    for i, (part, path, title) in enumerate(chapters):
        chap = chapters_by_path[path]
        body, heads = render(path, chap, chapters_by_path)
        if title:  # a chapter title of our own: the document's h1 stays as its first heading
            body = '<h1 id="%s">%s</h1>\n' % (chap, html.escape(title)) + body.replace(' id="%s"' % chap,
                                                                                       ' id="%s-doc"' % chap, 1)
            heads[0:0] = [(1, chap, title)]
        ch_title = next((t for (lvl, h, t) in heads if h == chap), path)
        secs = [(h, t) for (lvl, h, t) in heads if lvl == 2]
        if part not in parts:
            parts[part] = []
            order.append(part)
        parts[part].append((i + 1, chap, ch_title, secs, path, body))

    toc = ['<section class="toc"><h1 id="contents">Contents</h1>']
    book = []
    for pi, part in enumerate(order):
        toc.append('<div class="tpart">Part %d · %s</div><ol>' % (pi + 1, html.escape(part)))
        for (n, chap, t, secs, path, body) in parts[part]:
            toc.append('<li class="ch"><span class="n">%d</span><a href="#%s">%s</a></li>' % (n, chap, html.escape(t)))
            if secs:
                toc.append('<ul class="sec">%s</ul>' % "".join(
                    '<li><a href="#%s">%s</a></li>' % (h, html.escape(s)) for (h, s) in secs))
            book.append('<section class="chapter">%s</section>' % body.replace(
                "</h1>", '</h1>\n<div class="source">%s</div>' % html.escape(path), 1))
        toc.append("</ol>")
    toc.append("</section>")

    today = datetime.date.today().strftime("%d %B %Y").lstrip("0")
    cover = """
<section class="cover">
  <div class="mark"><div class="l1">P25 apps for PortaPack Mayhem</div><div class="l2">%s</div><div class="l3">%s</div></div>
  <div class="shots">%s</div>
  <h1 class="title">%s</h1>
  <div class="subtitle">%s</div>
  <div><span class="wip">VERSION %s · WORK IN PROGRESS</span></div>
  <div class="meta">
    <table>
      <tr><td>Edition</td><td>Version %s, built %s from the apps' documents</td></tr>
      <tr><td>Apps</td><td>P25 Voice, P25 Trunk, P25 Trunk 2 and P25 P2 Keyed, test %s, for Mayhem v3.0.0</td></tr>
      <tr><td>Author</td><td>yung-megafone</td></tr>
      <tr><td>License</td><td>GPL-2.0-or-later, without any warranty</td></tr>
    </table>
    <div class="ref hist"><table><tr><th>Version</th><th>Date</th><th>Changes</th></tr>%s</table></div>
  </div>
</section>""" % (MARK_TOP, MARK_LINE,
                 "".join('<img src="file://%s/apps/%s.png">' % (ROOT, s) for s in ("p25_voice/img/playing", "p25_trunk/img/call")),
                 html.escape(spec["title"]), html.escape(spec["subtitle"]), html.escape(spec["version"]),
                 html.escape(spec["version"]), today, TEST,
                 "".join("<tr><td><b>%s</b></td><td>%s</td><td>%s</td></tr>" % (html.escape(v), html.escape(d),
                         html.escape(c)) for v, d, c in spec["history"]))

    return """<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<title>%s v%s — %s</title>
<style>%s</style></head>
<body>%s%s%s</body></html>""" % (html.escape(spec["title"]), html.escape(spec["version"]), MARK_TOP, dark_css(CSS) if dark else CSS, cover, "\n".join(toc), "\n".join(book))


def print_pdf(html_path, pdf_path):
    """Qt WebEngine prints the HTML (this interpreter must have PySide6)."""
    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
    os.environ.setdefault("QTWEBENGINE_DISABLE_SANDBOX", "1")
    os.environ.setdefault("QTWEBENGINE_CHROMIUM_FLAGS", "--disable-gpu --allow-file-access-from-files")
    from PySide6.QtCore import QUrl, QMarginsF, QTimer
    from PySide6.QtGui import QPageLayout, QPageSize
    from PySide6.QtWidgets import QApplication
    from PySide6.QtWebEngineCore import QWebEnginePage, QWebEngineSettings

    app = QApplication([])
    page = QWebEnginePage()
    s = page.settings()
    s.setAttribute(QWebEngineSettings.WebAttribute.LocalContentCanAccessFileUrls, True)
    s.setAttribute(QWebEngineSettings.WebAttribute.LocalContentCanAccessRemoteUrls, False)
    result = {}

    def done(ok):
        if not ok:
            result["err"] = "the page did not load"
            app.quit()
            return
        # the same margins as the CSS @page rule: its margin boxes (the marking, the page number) print in them
        layout = QPageLayout(QPageSize(QPageSize.PageSizeId.Letter), QPageLayout.Orientation.Portrait,
                             QMarginsF(0.8, 0.95, 0.8, 0.95), QPageLayout.Unit.Inch)
        QTimer.singleShot(600, lambda: page.printToPdf(pdf_path, layout))

    def finished(path, ok):
        result["ok"] = ok
        app.quit()

    page.loadFinished.connect(done)
    page.pdfPrintingFinished.connect(finished)
    page.load(QUrl.fromLocalFile(os.path.abspath(html_path)))
    QTimer.singleShot(120000, app.quit)
    app.exec()
    if not result.get("ok"):
        sys.exit("PDF printing failed: %s" % result.get("err", "timeout"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", help="the PDF (default: release/out/%s.pdf)" % FILE)
    ap.add_argument("--dark", action="store_true", help="the dark theme (the PDF's name ends in -dark)")
    ap.add_argument("--html-only", action="store_true", help="write the HTML book next to --out and stop")
    a = ap.parse_args()
    out = a.out or os.path.join(ROOT, "release", "out", FILE + ("-dark" if a.dark else "") + ".pdf")
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    html_path = os.path.splitext(out)[0] + ".html"
    with open(html_path, "w", encoding="utf-8") as f:
        f.write(build_html(SPEC, dark=a.dark))
    if not a.html_only:
        print_pdf(html_path, out)
        os.remove(html_path)


if __name__ == "__main__":
    main()
