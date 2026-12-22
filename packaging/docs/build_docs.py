#!/usr/bin/env python3
"""Builds the HTML documentation that ships with Tachyon from the Markdown files of the repository.

Usage: build_docs.py --source REPO --out DIR --version X.Y.Z

Needs the "markdown" package. Links between shipped pages point to the HTML pages, links to repository files that
do not ship become plain text, and a link to a missing file or heading fails the build.
"""
import argparse
import html
import os
import re
import shutil
import sys

import markdown

# Source file -> (page, name in the navigation).
PAGES = [
    ("docs/getting-started.md", "index.html", "Getting started"),
    ("docs/viewer-guide.md", "viewer-guide.html", "Viewer"),
    ("apps/cli/README.md", "cli.html", "Command line"),
    ("apps/agent/README.md", "agent.html", "Capture agent"),
    ("apps/agent/LINUX.md", "agent-linux.html", "Capture on Linux"),
    ("docs/engine-integration.md", "engine-integration.html", "SDK and engine integration"),
    ("apps/report/README.md", "report.html", "CI reports"),
    ("apps/testbed/README.md", "testbed.html", "Demo program"),
]

STYLE = """
:root { color-scheme: light dark; --text: #1f2328; --muted: #59636e; --line: #d1d9e0; --code: #f3f5f7; --link: #0b62c4; }
@media (prefers-color-scheme: dark) {
  :root { --text: #e6e8eb; --muted: #9aa4af; --line: #3a424b; --code: #23292f; --link: #6cb2ff; }
  body { background: #171b1f; }
}
body { margin: 0; color: var(--text); font: 16px/1.6 system-ui, "Segoe UI", sans-serif; }
a { color: var(--link); }
.page { display: grid; grid-template-columns: 15rem minmax(0, 52rem); gap: 3rem; padding: 2rem; justify-content: center; }
nav { position: sticky; top: 2rem; align-self: start; font-size: 15px; }
nav strong { display: block; margin-bottom: .75rem; }
nav a { display: block; padding: .3rem 0; text-decoration: none; }
nav a[aria-current] { color: var(--text); font-weight: 600; }
nav small { display: block; margin-top: 1rem; color: var(--muted); }
h1 { margin-top: 0; line-height: 1.25; }
h2 { margin-top: 2.5rem; line-height: 1.3; }
h1, h2, h3 { text-wrap: balance; }
code { padding: .1em .3em; border-radius: 4px; background: var(--code); font: .88em ui-monospace, Consolas, monospace; }
pre { padding: .9rem 1rem; border-radius: 6px; background: var(--code); overflow-x: auto; }
pre code { padding: 0; background: none; }
.table { overflow-x: auto; }
table { border-collapse: collapse; font-size: 15px; }
th, td { padding: .45rem .7rem; border-bottom: 1px solid var(--line); text-align: left; vertical-align: top; }
img { max-width: 100%; }
@media (max-width: 60rem) { .page { display: block; padding: 1rem; } nav { position: static; margin-bottom: 2rem; } }
"""


def slugify(text, _separator="-"):
    """GitHub's heading anchors, which the links in the repository use."""
    text = re.sub(r"<[^>]+>", "", html.unescape(text)).strip().lower()
    return re.sub(r"[^\w\- ]", "", text).replace(" ", "-")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--source", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--version", required=True)
    args = parser.parse_args()
    source = os.path.abspath(args.source)

    shutil.rmtree(args.out, ignore_errors=True)
    os.makedirs(os.path.join(args.out, "images"))
    pages = {path: page for path, page, _ in PAGES}
    anchors, links, errors = {}, [], []

    for path, page, title in PAGES:
        with open(os.path.join(source, path), encoding="utf-8") as f:
            text = f.read()
        engine = markdown.Markdown(
            extensions=["tables", "fenced_code", "toc", "sane_lists"],
            extension_configs={"toc": {"slugify": slugify}},
        )
        body = engine.convert(text)
        anchors[page] = set(re.findall(r'\bid="([^"]+)"', body))

        def link(match):
            target, label = html.unescape(match.group(1)), match.group(2)
            if re.match(r"[a-z]+:", target):
                return match.group(0)
            file, _, anchor = target.partition("#")
            local = path if not file else os.path.normpath(os.path.join(os.path.dirname(path), file)).replace("\\", "/")
            if local not in pages:
                if not os.path.exists(os.path.join(source, local)):
                    errors.append(f"{path}: link to the missing file {target}")
                return label
            links.append((path, pages[local], anchor))
            return f'<a href="{"" if not file else pages[local]}{"#" + anchor if anchor else ""}">{label}</a>'

        def image(match):
            local = os.path.normpath(os.path.join(source, os.path.dirname(path), match.group(1)))
            if not os.path.isfile(local):
                errors.append(f"{path}: missing image {match.group(1)}")
                return ""
            shutil.copy(local, os.path.join(args.out, "images"))
            return f'src="images/{os.path.basename(local)}"'

        body = re.sub(r'<a href="([^"]+)">(.*?)</a>', link, body, flags=re.S)
        body = re.sub(r'src="([^"]+)"', image, body)
        body = body.replace("<table>", '<div class="table"><table>').replace("</table>", "</table></div>")
        nav = "\n".join(
            '<a href="' + p + '"' + (' aria-current="page"' if p == page else "") + ">" + html.escape(t) + "</a>"
            for _, p, t in PAGES
        )
        with open(os.path.join(args.out, page), "w", encoding="utf-8", newline="\n") as f:
            f.write(
                f'<!DOCTYPE html>\n<html lang="en">\n<head>\n<meta charset="utf-8">\n'
                f'<meta name="viewport" content="width=device-width, initial-scale=1">\n'
                f"<title>{html.escape(title)} - Tachyon</title>\n<style>{STYLE}</style>\n</head>\n<body>\n"
                f'<div class="page">\n<nav>\n<strong>Tachyon</strong>\n{nav}\n<small>Version {html.escape(args.version)}</small>\n'
                f"</nav>\n<main>\n{body}\n</main>\n</div>\n</body>\n</html>\n"
            )

    for path, page, anchor in links:
        if anchor and anchor not in anchors[page]:
            errors.append(f"{path}: link to the missing heading {page}#{anchor}")
    for e in errors:
        print(f"build_docs: {e}", file=sys.stderr)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
