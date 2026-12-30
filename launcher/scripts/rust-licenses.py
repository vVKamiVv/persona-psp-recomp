"""Collect the licence texts of the Rust packages built into the launcher.

    python -I launcher/scripts/rust-licenses.py <out file>

Cargo names the packages for this system, and the texts come from their sources in cargo's own folder, so the
file always fits launcher/Cargo.lock. The setup kit scripts put it in the kit as RUST-LICENSES.txt, beside
THIRD-PARTY.txt. A package that holds no text gets the one of another package from the same repository under
the same licence, or the standard text of its licence; if there is none either, the script stops.
"""
import json
import pathlib
import re
import subprocess
import sys

LAUNCHER = pathlib.Path(__file__).resolve().parent.parent
# LICENSE, LICENCE.md, UNLICENSE, LICENSE-MIT, COPYING, NOTICE, COPYRIGHT ...; not licenses.rs or .json
NAME = re.compile(r"((un)?licen[cs]e|copying|notice|copyright)[^.]*(\.(txt|md|apache2?|mit|bsd))?", re.I)

MIT = """MIT License

Copyright (c) {holder}

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE."""
# The copyright line of a repository whose packages name no authors, from its LICENSE file
HOLDERS = {"https://github.com/wravery/webview2-rs": "2021 Bill Avery"}

# webview2-com-sys holds Microsoft's WebView2LoaderStatic.lib without its licence: this is the WebView2 SDK's
WEBVIEW2 = """Copyright (C) Microsoft Corporation. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

   * Redistributions of source code must retain the above copyright
notice, this list of conditions and the following disclaimer.
   * Redistributions in binary form must reproduce the above
copyright notice, this list of conditions and the following disclaimer
in the documentation and/or other materials provided with the
distribution.
   * The name of Microsoft Corporation, or the names of its contributors
may not be used to endorse or promote products derived from this
software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE."""


def run(*args):
    return subprocess.run(args, cwd=LAUNCHER, check=True, stdout=subprocess.PIPE, encoding="utf-8").stdout


def packages():
    """The packages linked into the launcher on this system: dependencies, without build and test ones."""
    host = re.search(r"^host: (.+)$", run("rustc", "-vV"), re.M)[1]
    # quiet: Windows PowerShell would take cargo's progress on stderr for an error (setup-kit.ps1)
    meta = json.loads(run("cargo", "metadata", "--quiet", "--locked", "--all-features", "--format-version", "1",
                          "--filter-platform", host))
    nodes = {n["id"]: n for n in meta["resolve"]["nodes"]}
    root = meta["resolve"]["root"]
    seen, todo = set(), [root]
    while todo:
        i = todo.pop()
        if i not in seen:
            seen.add(i)
            todo += [d["pkg"] for d in nodes[i]["deps"] if any(k["kind"] is None for k in d["dep_kinds"])]
    return host, sorted((p for p in meta["packages"] if p["id"] in seen - {root}), key=lambda p: (p["name"], p["version"]))


def read(path):
    data = path.read_bytes()
    try:
        text = data.decode("utf-8-sig")
    except UnicodeDecodeError:
        text = data.decode("latin-1")
    return "\n".join(line.rstrip() for line in text.splitlines()).strip("\n")


def own_texts(p):
    """The texts a package holds, those of code it took from others in subfolders too. vendor/ is left out: it is
    a C library's source, which is only built in when the package is asked to (libdbus-sys)."""
    folder = pathlib.Path(p["manifest_path"]).parent
    files = (f for f in sorted(folder.rglob("*")) if NAME.fullmatch(f.name) and "vendor" not in f.relative_to(folder).parts)
    return [t for t in (read(f) for f in files if f.is_file()) if t]


def all_texts(pkgs):
    """{text: the packages it is for}"""
    own = {p["id"]: own_texts(p) for p in pkgs}
    out = {}
    for p in pkgs:
        texts, licence, repo = own[p["id"]], p["license"] or "", p["repository"]
        if not texts and repo:
            texts = next((own[q["id"]] for q in pkgs if (q["repository"], q["license"]) == (repo, licence) and own[q["id"]]), [])
        if not texts and "MIT" in re.split(r"\W+OR\W+|/", licence):
            authors = ", ".join(re.sub(r"\s*<.*?>", "", a) for a in p["authors"]) or f"the {p['name']} authors"
            texts = [MIT.format(holder=HOLDERS.get(repo, authors))]
        if not texts and licence == "MPL-2.0":      # its text names no holder: any package's will do
            texts = next((own[q["id"]] for q in pkgs if q["license"] == licence and own[q["id"]]), [])
        if not texts:
            sys.exit(f"{p['name']} {p['version']} ({licence or 'no licence named'}) holds no licence text: add it to {__file__}")
        if p["name"] == "webview2-com-sys":
            texts = texts + [WEBVIEW2]
        for t in texts:
            out.setdefault(t, []).append(f"{p['name']} {p['version']}")
    return out


def main():
    host, pkgs = packages()
    texts = all_texts(pkgs)
    texts.setdefault(MIT.format(holder="The Rust Project Contributors"), []).append("Rust's standard library")
    rule = "=" * 100
    out = [f"Licences of the Rust packages in the launcher ({host})\n{rule}\n\n"
           f"The {len(pkgs)} packages below and Rust's standard library are built into the launcher. Each licence text follows\n"
           "the packages it came with. Where a package offers a choice of licences, all of its texts are here. The source of\n"
           "each package is at https://crates.io. The parts of the standard library are listed in COPYRIGHT-library.html,\n"
           "in the documentation of every Rust toolchain.\n"]
    out += [f"{p['name']} {p['version']} - {p['license']}" for p in pkgs]
    for text, names in sorted(texts.items(), key=lambda x: x[1][0].lower()):
        out.append(f"\n{rule}\n" + ", ".join(dict.fromkeys(names)) + f"\n{rule}\n\n{text}")
    pathlib.Path(sys.argv[1]).write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
    print(f"{sys.argv[1]}: {len(pkgs)} packages, {len(texts)} licence texts")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main()
