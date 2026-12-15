# RoLang documentation

Start with **[The RoLang Book](The_RoLang_Book.md)** — a complete,
illustrated tour of the language built from the runnable programs
in [`../examples/`](../examples): core syntax, all twenty-eight imports,
all eight mods, the all-in-one megaproject, and how RoLang stays
fast. Every example program is reprinted in full in its appendix.

The rest of the documentation set:

| Document | What it is |
|---|---|
| [The_RoLang_Book.md](The_RoLang_Book.md) | The book: chapters with snippets from the examples, pictures, a full example gallery, and a command reference |
| [`../SPEC.md`](../SPEC.md) | The normative language specification |
| [`../GUIDE.md`](../GUIDE.md) | The crash-course guide |
| [`../README.md`](../README.md) | Project overview, import/mod lists, benchmark summary |
| [`../benchmarks/README.md`](../benchmarks/README.md) | Speed-test methodology and latest results |
| [`images/`](images/) | Diagrams used by the book (regenerate with `python3 tools/make_pictures.py`) |
| [`tools/make_pictures.py`](tools/make_pictures.py) | Generates the book's SVG pictures |

Quick start:

```sh
make install                                # build + install rolang 1.10.0
rolang run examples/hello.ro                # first program
rolang run examples/concurrency.ro          # threads/processes/tasks
ROLANG_GUI_HEADLESS=1 ROLANG_AI_SIM=1 \
  rolang run examples/megaproject/main.ro status   # everything at once
make test                                   # full parity test suite
python3 tests/run_ten_each.py               # every import/mod case, interp == native
python3 tests/import_sweep.py               # 100 generated checks per import and mod
python3 tests/run_rostudio_projects.py --all # every case through the RoStudio IDE
python3 documentation/tools/build_appendix.py  # regenerate the book's example appendix
python3 benchmarks/run_benchmarks.py --rounds 3 --every 120 --reps 11
```
