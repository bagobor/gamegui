#!/usr/bin/env python3
"""Builds the gamegui web site into a directory of static files.

The site is the documentation (README.md and docs/*.md, rendered), the home
page and the playground (web/), and the library compiled to WebAssembly
(the `playground` target of an Emscripten build). web/build.sh runs the whole
thing; this script is the part after the compiler.

    python3 web/build.py --engine build/web --out build/site
"""

import argparse
import base64
import hashlib
import html
import io
import json
import re
import shutil
import sys
import tarfile
import urllib.request
import zlib
from pathlib import Path

import markdown
from fontTools import subset
from pygments import highlight
from pygments.formatters import HtmlFormatter
from pygments.lexers import get_lexer_by_name

REPO = Path(__file__).resolve().parent.parent
WEB = REPO / "web"
GITHUB = "https://github.com/bagobor/gamegui"
SITE = "https://bagobor.github.io/gamegui/"
# A file build() leaves in its output, so that it clears only its own.
MARK = ".gamegui-site"

# Output name, source, name in the header, window caption.
PAGES = [
    ("index", "README.md", "Guide", "gamegui"),
    ("xml-reference", "docs/xml-reference.md", "XML layouts", None),
    ("window-types", "docs/window-types.md", "Window types", None),
    ("scripting", "docs/scripting.md", "Scripting", None),
    ("host-input", "docs/host-input.md", "Host input", None),
    ("web-playground", "docs/web-playground.md", "In the browser", None),
]

# The editor of the playground. The package is fetched from the npm registry
# and checked against the registry's own integrity value for this version.
CODEMIRROR_URL = "https://registry.npmjs.org/codemirror/-/codemirror-5.65.21.tgz"
CODEMIRROR_SHA512 = "6teYk0bA0nR3QP0ihGMoxuKzpl5W80FpnHpBJpgy66NK3cZv5b/d/HY8PnRvfSsCG1MTfr92u2WUl+wT0E40mQ=="
CODEMIRROR_FILES = [
    "LICENSE",
    "lib/codemirror.js",
    "lib/codemirror.css",
    "mode/xml/xml.js",
    "mode/lua/lua.js",
    "addon/hint/show-hint.js",
    "addon/hint/show-hint.css",
    "addon/edit/closetag.js",
    "addon/edit/matchbrackets.js",
    "addon/edit/matchtags.js",
    "addon/fold/xml-fold.js",
    "addon/selection/active-line.js",
]

# What the site's text needs of DejaVu Sans: Latin, punctuation, arrows, and
# Cyrillic for names. The files the library ships cover far more scripts.
FONT_RANGES = [(0x20, 0x17F), (0x2010, 0x2027), (0x2030, 0x203A), (0x20AC, 0x20AC),
               (0x2190, 0x2193), (0x2212, 0x2212), (0x2260, 0x2265), (0x400, 0x45F)]


def fill(template, values):
    """Replaces each {{name}} in the template."""
    def value(match):
        name = match.group(1)
        if name not in values:
            raise KeyError(f"template wants {{{{{name}}}}}")
        return values[name]
    return re.sub(r"\{\{([\w:./-]+)\}\}", value, template)


def header(root, current):
    links = []
    for name, _, label, _ in PAGES:
        href = f"{root}docs/" + ("" if name == "index" else name + ".html")
        links.append((name, href, label))
    links.append(("playground", f"{root}playground/", "Playground"))
    nav = "\n".join(
        '\t\t<a href="{}"{}>{}</a>'.format(href, ' aria-current="page"' if name == current else "", label)
        for name, href, label in links)
    return (f'<header class="site-header">\n\t<a class="brand" href="{root}">gamegui</a>\n'
            f'\t<nav aria-label="Site">\n{nav}\n\t</nav>\n'
            f'\t<a class="repo" href="{GITHUB}">GitHub</a>\n</header>')


def playground_link(root, xml, lua=""):
    """A link that opens the playground with this source (see playground.js)."""
    packer = zlib.compressobj(9, zlib.DEFLATED, -15)
    packed = packer.compress(json.dumps({"xml": xml, "lua": lua}).encode()) + packer.flush()
    return f"{root}playground/#z=" + base64.urlsafe_b64encode(packed).decode().rstrip("=")


def code(path, language):
    text = (REPO / path).read_text()
    return highlight(text, get_lexer_by_name(language), HtmlFormatter(nowrap=True))


# --- documentation -----------------------------------------------------------

def rewrite_links(page_html, source, sources):
    """Points a page's relative links at the site, or at the repository."""
    here = (REPO / source).parent

    def target(match):
        attribute, url = match.group(1), match.group(2)
        if url.startswith(SITE):
            # a page of the site linking to the site, which a preview build is too
            return f'{attribute}="../{url[len(SITE):]}"'
        if re.match(r"^(#|[a-z]+:|//)", url):
            return match.group(0)
        path, _, fragment = url.partition("#")
        resolved = (here / path).resolve()
        try:
            relative = resolved.relative_to(REPO).as_posix()
        except ValueError:
            return match.group(0)
        if relative in sources:
            name = sources[relative]
            url = "./" if name == "index" else name + ".html"
        elif relative.startswith("docs/images/"):
            url = relative[len("docs/"):]
        else:
            kind = "tree" if resolved.is_dir() else "blob"
            url = f"{GITHUB}/{kind}/master/{relative}"
        if fragment:
            url += "#" + fragment
        return f'{attribute}="{url}"'

    return re.sub(r'\b(href|src)="([^"]+)"', target, page_html)


def add_playground_links(page_html, root):
    """Layouts shown in the documentation open in the playground."""
    def block(match):
        text = html.unescape(re.sub(r"<[^>]+>", "", match.group(1)))
        if "<root>" not in text:
            return match.group(0)
        link = playground_link(root, text.strip() + "\n")
        return (f'<div class="code-block">{match.group(0)}'
                f'<a class="try" href="{link}">Open in the playground</a></div>')
    return re.sub(r'<div class="codehilite">(.*?)</div>', block, page_html, flags=re.S)


def render_page(name, source, caption, template, sources, out):
    text = (REPO / source).read_text()
    # Badges are for the repository's front page.
    text = "\n".join(line for line in text.split("\n")
                     if not re.match(r"^\[?!\[[^\]]*\]\([^)]*(shields\.io|badge\.svg)", line))
    title = re.search(r"^# (.+)$", text, re.M)
    text = re.sub(r"^# .+\n", "", text, count=1, flags=re.M)
    caption = caption or title.group(1)

    md = markdown.Markdown(
        extensions=["tables", "fenced_code", "codehilite", "toc", "sane_lists"],
        extension_configs={
            "codehilite": {"guess_lang": False, "css_class": "codehilite"},
            "toc": {"permalink": "#", "permalink_title": "Link to this section", "toc_depth": "2-4"},
        })
    body = md.convert(text)
    body = rewrite_links(body, source, sources)
    body = add_playground_links(body, "../")
    body = re.sub(r"<table>.*?</table>", lambda m: f'<div class="table-scroll">{m.group(0)}</div>', body, flags=re.S)

    contents = "\n".join(
        f'\t\t\t<li><a href="#{token["id"]}">{token["name"]}</a></li>'
        for token in md.toc_tokens)
    page = fill(template, {
        "title": caption if name != "index" else "Guide",
        "caption": caption,
        "header": header("../", name),
        "contents": contents,
        "body": body,
        "source": f"{GITHUB}/blob/master/{source}",
        "root": "../",
    })
    path = out / "docs" / (name + ".html")
    path.write_text(page)


# --- third-party files ---------------------------------------------------------

def codemirror(cache, out):
    archive = cache / "codemirror-5.65.21.tgz"
    if not archive.exists():
        cache.mkdir(parents=True, exist_ok=True)
        print("fetching", CODEMIRROR_URL)
        with urllib.request.urlopen(CODEMIRROR_URL, timeout=60) as response:
            archive.write_bytes(response.read())
    data = archive.read_bytes()
    digest = base64.b64encode(hashlib.sha512(data).digest()).decode()
    if digest != CODEMIRROR_SHA512:
        archive.unlink()
        sys.exit(f"{CODEMIRROR_URL}: not the file this build expects (sha512 {digest})")
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tar:
        for name in CODEMIRROR_FILES:
            target = out / "assets" / "vendor" / "codemirror" / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(tar.extractfile("package/" + name).read())


def fonts(out):
    codepoints = [c for first, last in FONT_RANGES for c in range(first, last + 1)]
    target = out / "assets" / "fonts"
    target.mkdir(parents=True, exist_ok=True)
    for name in ("DejaVuSans", "DejaVuSans-Bold"):
        options = subset.Options()
        options.flavor = "woff2"
        options.layout_features = ["kern", "liga"]
        font = subset.load_font(str(REPO / "bin/data/font" / (name + ".ttf")), options)
        subsetter = subset.Subsetter(options)
        subsetter.populate(unicodes=codepoints)
        subsetter.subset(font)
        subset.save_font(font, str(target / (name + ".woff2")), options)
    shutil.copy(REPO / "bin/data/font/DejaVu-LICENSE.txt", target)


# --- the site --------------------------------------------------------------------

def build(engine, out, cache):
    # Before anything is cleared: a build that cannot finish leaves the old site.
    engine_files = [engine / name for name in ("playground.js", "playground.wasm", "playground.data")]
    for path in engine_files:
        if not path.exists():
            sys.exit(f"{path} is missing: build the `playground` target first (web/build.sh)")
    if out.exists():
        # Only a directory this script wrote is cleared: --out may name any.
        if not out.is_dir() or (any(out.iterdir()) and not (out / MARK).exists()):
            sys.exit(f"{out} is not a site this script built (it has no {MARK}), so it is left alone")
        shutil.rmtree(out)
    out.mkdir(parents=True)
    (out / MARK).write_text("")
    (out / ".nojekyll").write_text("")

    shutil.copytree(WEB / "assets", out / "assets")
    codemirror(cache, out)
    fonts(out)

    (out / "engine").mkdir()
    for path in engine_files:
        shutil.copy(path, out / "engine")

    shutil.copytree(WEB / "playground", out / "playground")
    page = out / "playground" / "index.html"
    page.write_text(fill(page.read_text(), {"header": header("../", "playground")}))

    (out / "docs").mkdir()
    shutil.copytree(REPO / "docs" / "images", out / "docs" / "images")
    template = (WEB / "templates" / "page.html").read_text()
    sources = {source: name for name, source, _, _ in PAGES}
    for name, source, _, caption in PAGES:
        render_page(name, source, caption, template, sources, out)

    hello_xml = (WEB / "playground/examples/hello.xml").read_text()
    hello_lua = (WEB / "playground/examples/hello.lua").read_text()
    (out / "index.html").write_text(fill((WEB / "templates" / "home.html").read_text(), {
        "header": header("./", None),
        "hello-xml": code("web/playground/examples/hello.xml", "xml"),
        "hello-lua": code("web/playground/examples/hello.lua", "lua"),
        "hello-link": playground_link("./", hello_xml, hello_lua),
        "github": GITHUB,
    }))

    size = sum(f.stat().st_size for f in out.rglob("*") if f.is_file())
    print(f"site: {out} ({size / 1e6:.1f} MB)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--engine", type=Path, default=REPO / "build/web",
                        help="directory with playground.js, .wasm and .data")
    parser.add_argument("--out", type=Path, default=REPO / "build/site")
    parser.add_argument("--cache", type=Path, default=REPO / "build/site-cache",
                        help="where downloaded third-party files are kept")
    arguments = parser.parse_args()
    build(arguments.engine.resolve(), arguments.out.resolve(), arguments.cache.resolve())
