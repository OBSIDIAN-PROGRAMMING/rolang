import * as cp from 'child_process';
import * as fs from 'fs';
import * as vscode from 'vscode';
import {
    LanguageClient,
    LanguageClientOptions,
    ServerOptions,
    TransportKind
} from 'vscode-languageclient/node';

let client: LanguageClient | undefined;
let runTerminal: vscode.Terminal | undefined;

function rolangPath(): string {
    return vscode.workspace.getConfiguration('rolang').get<string>('path', 'rolang');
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
            const editor = vscode.window.activeTextEditor;
            if (editor && editor.document.isDirty) {
                await editor.document.save();
            }
            const htmlPath = file.fsPath.replace(/\.ro$/, '.html');
            runTool(['preview', file.fsPath, '-o', htmlPath], (stdout, _stderr, code) => {
                if (code !== 0) {
                    void vscode.window.showErrorMessage(`RoLang: web preview failed (exit ${code}).`);
                    return;
                }
                let html = '';
                try {
                    html = fs.readFileSync(htmlPath, 'utf8');
                } catch {
                    void vscode.window.showErrorMessage('RoLang: web preview produced no page.');
                    return;
                }
                const panel = vscode.window.createWebviewPanel(
                    'rolangWebPreview', 'RoLang Web Preview', vscode.ViewColumn.Beside,
                    { enableScripts: true });
                panel.webview.html = html;
                void stdout;
            });
        }),
        vscode.commands.registerCommand('rolang.restartLsp', async () => {
            if (client) {
                await client.restart();
                output.appendLine('RoLang language server restarted.');
            }
        })
    );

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
