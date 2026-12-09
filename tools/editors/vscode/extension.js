// The Keel extension for VS Code: runs `keel lsp` (keel-lsp(1)) for every .kl file, so the
// editor shows its diagnostics, proof status lenses, hovers, definitions, formatting and rename.
"use strict";

const vscode = require("vscode");
const { LanguageClient } = require("vscode-languageclient/node");

let client;

function activate(context) {
  const keel = vscode.workspace.getConfiguration("keel").get("path", "keel");
  const server = { command: keel, args: ["lsp"] };
  client = new LanguageClient(
    "keel",
    "Keel",
    { run: server, debug: server },
    { documentSelector: [{ scheme: "file", language: "keel" }] }
  );
  context.subscriptions.push({ dispose: () => client && client.stop() });
  return client.start();
}

function deactivate() {
  return client ? client.stop() : undefined;
}

module.exports = { activate, deactivate };
