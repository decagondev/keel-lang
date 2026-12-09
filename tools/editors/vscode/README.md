# The Keel extension for VS Code

A sample extension that starts `keel lsp` (keel-lsp(1)) for every `.kl` file, so VS Code shows:

- keel's diagnostics as you type;
- each function's proof status above it (`proven in 12 ms`, `failed: V0006`);
- hovers with types, declarations and contracts;
- go to definition, formatting and rename.

It has no grammar of its own, so there is no syntax colouring yet.

## Installing it

Build keel first (CONTRIBUTING.md), and put it on your `PATH`, or set **keel.path** in VS Code's settings to the binary, such as `/home/me/keel/build/release/bin/keel`.

Then, from this directory:

```sh
npm install
npx @vscode/vsce package
code --install-extension keel-0.1.0.vsix
```

To try it without packaging, open this directory in VS Code and press F5: a second window starts with the extension loaded.

## Settings

| Setting | Default | Meaning |
|---|---|---|
| `keel.path` | `keel` | The keel binary; the server is `<keel.path> lsp` |

## Files

- `package.json`: the extension's manifest. It declares the `keel` language for `.kl` files, and the setting.
- `extension.js`: starts the language client with `keel lsp` over stdio.
- `language-configuration.json`: `//` comments and brackets, as keel-lexical(7) has them.

`tests/smoke/editors/check_vscode.py` checks these files against keel-lsp(1).
