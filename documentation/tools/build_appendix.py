#!/usr/bin/env python3
"""Regenerate Appendix A/B/C of The_RoLang_Book.md from examples/.

Run from the repo root:  python3 documentation/tools/build_appendix.py
Strips any existing appendix (from '## Appendix A') and rebuilds it:
an index of every example program, the full verbatim gallery, and
the command reference.
"""
import glob
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BOOK = os.path.join(ROOT, "documentation", "The_RoLang_Book.md")


def purpose(path):
    try:
        lines = open(path, errors="replace").read().splitlines()
    except OSError:
        return ""
    for ln in lines[:6]:
        s = ln.strip()
        if s.startswith("//"):
            s = s[2:].strip()
            if s.lower().startswith("run it"):
                continue
            return s.rstrip(".")[:110]
        if s:
            break
    return os.path.basename(path).replace(".ro", "").replace("_", " ")


def main():
    files = sorted(
        os.path.relpath(p, ROOT)
        for p in glob.glob(os.path.join(ROOT, "examples", "**", "*.ro"), recursive=True)
    )
    t = open(BOOK).read()
    idx = t.find("## Appendix A")
    if idx > 0:
        t = t[:idx]
    out = []
    out.append("## Appendix A — Example index\n")
    out.append("Every program in [`../examples/`](../examples), with the one-line purpose from its header comment. Run any of them with `rolang run <file>` (megaproject: see Chapter 6).\n")
    out.append("| Example | What it shows |")
    out.append("|---|---|")
    for f in files:
        out.append(f"| [`{f}`](../{f}) | {purpose(os.path.join(ROOT, f))} |")
    out.append("")
    out.append("## Appendix B — The full example gallery\n")
    out.append("Every example program, complete and verbatim, so this book is self-contained. Open an entry to read the code; run it from the repo root with `rolang run <path>`.\n")
    for f in files:
        src = open(os.path.join(ROOT, f), errors="replace").read().rstrip("\n")
        out.append(f'<details><summary><code>{f}</code> — {purpose(os.path.join(ROOT, f))}</summary>\n')
        out.append("```ro")
        out.append(src)
        out.append("```")
        out.append("</details>\n")
    out.append("## Appendix C — Command reference\n")
    out.append("""```
rolang run <file.ro>        run a RoLang program (interpreter)
rolang <file.ro>            shorthand for `run`
rolang check <file.ro>      parse and validate without running
rolang compile <file.ro> -o <prog>
                            compile to a native binary (via C; -O0..-O3, -Os)
rolang compile <file.ro> --emit-c <file.c>
                            emit generated C only
rolang fmt [--check|--stdout] <file.ro>
                            format (4-space indent, single-} block closes)
rolang build [target]       bundle a project/file into one runnable .ro
rolang preview <file.ro> [-o out.html | --stdout]
                            build a web_dev page to HTML (RoStudio's
                            Web Dev live preview, headless)
rolang new <name>           scaffold a project (rolang.toml + src/)
rolang init <name>          create <name>.ro (hello world)
rolang repl                 interactive REPL with persistent state
rolang lsp                  language server over stdio
rolang debug <file.ro>      run under the RoStudio debugger protocol
                            (breakpoints/step/eval; env:
                             ROSTUDIO_DEBUG_BREAKPOINTS,
                             ROSTUDIO_DEBUG_STOP_ON_ENTRY=1,
                             ROSTUDIO_DEBUG_BREAK_ON_ERROR=1)
rolang --version            print the version (1.12.0)
rolang --help               the built-in help, including the import list
```

Environment variables that change behavior (same in both engines):

```
ROLANG_GUI_HEADLESS=1   GUI import prints a transcript instead of opening a window
ROLANG_AI_SIM=1         AI import uses the built-in simulated model (no server)
ROLANG_WEB_PREVIEW=path build_web_page also writes the page to path (run/preview)
```

Exit codes: `0` success; compile-time type errors `4`, other
compile errors `1`; runtime error kinds — file=2, divzero=3,
type=4, range=5, parse=6, input=7, network=8, permission=9,
state=10, assert=11, math=12, memory=13, timeout=14; CLI usage
errors `2`; a `main` returning `Result` exits with its error
kind's code.
""")
    with open(BOOK, "w") as fh:
        fh.write(t + "\n".join(out) + "\n")
    print("appendix rebuilt:", len(files), "examples")


if __name__ == "__main__":
    main()
