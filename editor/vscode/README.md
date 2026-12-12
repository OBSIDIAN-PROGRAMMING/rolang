# RoLang for VS Code

Language support for [RoLang](https://github.com/Rolang-Programmimg/rolang):
syntax highlighting, snippets, run/check/format commands, and a language
server client (`rolang lsp`) with live diagnostics, hover, go-to-definition,
find-references, completion, signature help, workspace symbols, code actions,
and semantic rename.

## Requirements

- VS Code 1.85 or newer.
- The `rolang` binary on your `PATH` (see the
  [RoLang README](https://github.com/Rolang-Programmimg/rolang#build-and-run)),
  or set **rolang.path** to its full path.

Example:

```ro
rolang::import::<quickprt>

stack->main() {
    prt_("Hello, {}!", "world");
  }
}
```

## Commands

| Command | What it does |
|---|---|
| `RoLang: Run Current File` | Runs the current `.ro` file in a terminal (`rolang run`). |
| `RoLang: Check Current File` | Runs `rolang check` and reports the first diagnostic. |
| `RoLang: Format Current File` | Formats in place with `rolang fmt` (saves first). |
| `RoLang: Restart Language Server` | Restarts `rolang lsp`. |

Settings: `rolang.path` (binary path) and `rolang.enableLsp` (default on).

## Building the extension

```sh
cd editor/vscode
npm install
npm run compile   # produces out/extension.js
```

Then press **F5** in VS Code to launch an Extension Development Host, or
package a `.vsix` with `npx @vscode/vsce package` and install it from the
Extensions view (**Install from VSIX…**).

The grammar (`syntaxes/rolang.tmLanguage.json`), snippets, and language
configuration also work on their own if you only copy those contributions
into another editor that speaks TextMate grammars.
