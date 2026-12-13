import * as cp from 'child_process';
import * as fs from 'fs';
import * as os from 'os';
import * as path from 'path';
import * as vscode from 'vscode';
import {
    LanguageClient,
    LanguageClientOptions,
    ServerOptions,
    TransportKind
} from 'vscode-languageclient/node';

let client: LanguageClient | undefined;
let runTerminal: vscode.Terminal | undefined;
let previewPanel: vscode.WebviewPanel | undefined;
let previewUri: vscode.Uri | undefined;
let previewTimer: NodeJS.Timeout | undefined;
let previewBusy = false;

function rolangPath(): string {
    return vscode.workspace.getConfiguration('rolang').get<string>('path', 'rolang');
}

function execFileText(command: string, args: string[]): Promise<string | null> {
    return new Promise((resolve) => {
        cp.execFile(command, args, { maxBuffer: 16 * 1024 * 1024 }, (error, stdout) => {
            resolve(error ? null : stdout);
        });
    });
}

function currentRoFile(): vscode.Uri | undefined {
    const editor = vscode.window.activeTextEditor;
    if (!editor || editor.document.languageId !== 'rolang') {
        void vscode.window.showWarningMessage('RoLang: open a .ro file first.');
        return undefined;
    }
    return editor.document.uri;
}

function runTool(args: string[], onDone?: (stdout: string, stderr: string, code: number) => void): void {
    const output = vscode.window.createOutputChannel('RoLang');
    output.show(true);
    output.appendLine(`$ ${rolangPath()} ${args.join(' ')}`);
    cp.execFile(rolangPath(), args, (error, stdout, stderr) => {
        if (stdout) { output.append(stdout); }
        if (stderr) { output.append(stderr); }
        const code = error && typeof (error as { code?: unknown }).code === 'number'
            ? (error as { code: number }).code
            : error ? 1 : 0;
        output.appendLine(`(exit ${code})`);
        if (onDone) { onDone(stdout, stderr, code); }
    });
}

function execQuiet(args: string[]): Promise<number> {
    return new Promise((resolve) => {
        cp.execFile(rolangPath(), args, (error) => {
            const code = error && typeof (error as { code?: unknown }).code === 'number'
                ? (error as { code: number }).code
                : error ? 1 : 0;
            resolve(code);
        });
    });
}

// (Re)build the web_dev page for previewUri and push it into the panel.
// Silent failures keep the last good page (live edits); the explicit
// command passes showError to surface the first failure.
async function refreshPreviewPanel(showError: boolean): Promise<void> {
    if (!previewPanel || !previewUri || previewBusy) { return; }
    previewBusy = true;
    try {
        const doc = await vscode.workspace.openTextDocument(previewUri);
        if (doc.isDirty) {
            await doc.save();
        }
        const htmlPath = previewUri.fsPath.replace(/\.ro$/, '.html');
        const code = await execQuiet(['preview', previewUri.fsPath, '-o', htmlPath]);
        if (code !== 0) {
            if (showError) {
                void vscode.window.showErrorMessage(`RoLang: web preview failed (exit ${code}).`);
            }
            return;
        }
        let html = '';
        try {
            html = fs.readFileSync(htmlPath, 'utf8');
        } catch {
            if (showError) {
                void vscode.window.showErrorMessage('RoLang: web preview produced no page.');
            }
            return;
        }
        previewPanel.webview.html = html;
    } finally {
        previewBusy = false;
    }
}

export function activate(context: vscode.ExtensionContext): void {
    const output = vscode.window.createOutputChannel('RoLang');

    context.subscriptions.push(
        vscode.commands.registerCommand('rolang.runFile', () => {
            const file = currentRoFile();
            if (!file) { return; }
            if (!runTerminal) {
                runTerminal = vscode.window.createTerminal('RoLang');
                context.subscriptions.push(runTerminal);
            }
            runTerminal.show(true);
            runTerminal.sendText(`${rolangPath()} run "${file.fsPath}"`);
        }),
        vscode.commands.registerCommand('rolang.checkFile', () => {
            const file = currentRoFile();
            if (!file) { return; }
            runTool(['check', file.fsPath], (_stdout, stderr, code) => {
                if (code === 0) {
                    void vscode.window.showInformationMessage('RoLang: check passed.');
                } else {
                    void vscode.window.showErrorMessage(`RoLang: check failed (exit ${code}): ${stderr.trim().split('\n')[0] ?? ''}`);
                }
            });
        }),
        vscode.commands.registerCommand('rolang.formatFile', async () => {
            const file = currentRoFile();
            if (!file) { return; }
            const editor = vscode.window.activeTextEditor;
            if (editor && editor.document.isDirty) {
                await editor.document.save();
            }
            runTool(['fmt', file.fsPath], (_stdout, _stderr, code) => {
                if (code === 0) {
                    void vscode.window.showInformationMessage('RoLang: formatted.');
                } else {
                    void vscode.window.showErrorMessage(`RoLang: format failed (exit ${code}).`);
                }
            });
        }),
        vscode.commands.registerCommand('rolang.previewFile', async () => {
            const file = currentRoFile();
            if (!file) { return; }
            previewUri = file;
            if (previewPanel) {
                previewPanel.reveal(vscode.ViewColumn.Beside);
            } else {
                previewPanel = vscode.window.createWebviewPanel(
                    'rolangWebPreview', 'RoLang Web Preview', vscode.ViewColumn.Beside,
                    { enableScripts: true });
                previewPanel.onDidDispose(() => {
                    previewPanel = undefined;
                    previewUri = undefined;
                    if (previewTimer) { clearTimeout(previewTimer); }
                });
            }
            await refreshPreviewPanel(true);
        }),
        vscode.commands.registerCommand('rolang.restartLsp', async () => {
            if (client) {
                await client.restart();
                output.appendLine('RoLang language server restarted.');
            }
        })
    );

    // Live Web Dev preview: while a preview panel is open, edits to
    // its file rebuild the page on a debounce (matching RoStudio's
    // live pane); the panel itself can be dragged into a floating
    // window like any editor tab.
    context.subscriptions.push(vscode.workspace.onDidChangeTextDocument((e) => {
        if (!previewPanel || !previewUri || e.document.uri.toString() !== previewUri.toString()) { return; }
        if (previewTimer) { clearTimeout(previewTimer); }
        previewTimer = setTimeout(() => { void refreshPreviewPanel(false); }, 600);
    }));

    // Document formatting (Shift+Alt+F, format-on-save): the language
    // server does not advertise formatting, so format through
    // `rolang fmt --stdout` on a temp copy of the buffer text -- the
    // same approach RoStudio uses, applied only as a full-document edit.
    context.subscriptions.push(vscode.languages.registerDocumentFormattingEditProvider('rolang', {
        async provideDocumentFormattingEdits(document: vscode.TextDocument) {
            const text = document.getText();
            const tmp = path.join(os.tmpdir(), `rolang-fmt-${process.pid}-${Date.now()}.ro`);
            try {
                await fs.promises.writeFile(tmp, text, 'utf8');
                const formatted = await execFileText(rolangPath(), ['fmt', '--stdout', tmp]);
                if (formatted === null || formatted === text) { return []; }
                const full = new vscode.Range(document.positionAt(0), document.positionAt(text.length));
                return [vscode.TextEdit.replace(full, formatted)];
            } catch {
                return [];
            } finally {
                fs.promises.unlink(tmp).catch(() => undefined);
            }
        }
    }));

    // Tasks (Terminal -> Run Task): run/check/build/compile for the
    // current file, with diagnostics matched by the $rolang problem
    // matcher contributed in package.json.
    context.subscriptions.push(vscode.tasks.registerTaskProvider('rolang', {
        provideTasks() {
            const mk = (name: string, args: string[], detail: string, group?: vscode.TaskGroup) => {
                const def: vscode.TaskDefinition = { type: 'rolang', command: name };
                const task = new vscode.Task(def, vscode.TaskScope.Workspace, name, 'rolang',
                    new vscode.ProcessExecution(rolangPath(), args), '$rolang');
                task.detail = detail;
                if (group) { task.group = group; }
                return task;
            };
            return [
                mk('run', ['run', '${file}'], 'rolang run ${file}'),
                mk('check', ['check', '${file}'], 'rolang check ${file}', vscode.TaskGroup.Build),
                mk('build', ['build', '${file}'], 'rolang build ${file}', vscode.TaskGroup.Build),
                mk('compile', ['compile', '${file}', '-o', '${workspaceFolder}/out/${fileBasenameNoExtension}'],
                    'rolang compile ${file} to a native binary', vscode.TaskGroup.Build),
            ];
        },
        resolveTask(task: vscode.Task) { return task; }
    }));

    // Debugger: VS Code speaks DAP; src/debugAdapter.ts bridges it to
    // the `rolang debug` line protocol (breakpoints, stepping, stack,
    // variables, eval, variable editing, logpoints, break-on-error).
    context.subscriptions.push(vscode.debug.registerDebugAdapterDescriptorFactory('rolang', {
        createDebugAdapterDescriptor() {
            const adapterPath = path.join(context.extensionPath, 'out', 'debugAdapter.js');
            return new vscode.DebugAdapterExecutable(process.execPath, [adapterPath]);
        }
    }));

    if (!vscode.workspace.getConfiguration('rolang').get<boolean>('enableLsp', true)) {
        return;
    }

    const serverOptions: ServerOptions = {
        command: rolangPath(),
        args: ['lsp'],
        options: { env: { ...process.env } },
        transport: TransportKind.stdio
    };
    const clientOptions: LanguageClientOptions = {
        documentSelector: [
            { scheme: 'file', language: 'rolang' },
            { scheme: 'untitled', language: 'rolang' }
        ],
        synchronize: {
            fileEvents: vscode.workspace.createFileSystemWatcher('**/*.ro')
        },
        outputChannelName: 'RoLang LSP'
    };
    client = new LanguageClient('rolang', 'RoLang Language Server', serverOptions, clientOptions);
    client.onDidChangeState((event) => {
        output.appendLine(`RoLang LSP state: ${event.newState}`);
    });
    client.start().then(undefined, (reason: unknown) => {
        void vscode.window.showErrorMessage(
            `RoLang: could not start the language server (${String(reason)}). ` +
            `Is rolang on your PATH, or set rolang.path?`);
    });
    context.subscriptions.push({ dispose: () => { if (client) { void client.stop(); } } });
}

export function deactivate(): Thenable<void> | undefined {
    return client ? client.stop() : undefined;
}
