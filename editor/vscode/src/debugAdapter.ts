// RoLang Debug Adapter (Debug Adapter Protocol) for VS Code.
//
// Bridges VS Code's DAP to the `rolang debug` adapter protocol -- the
// same line protocol RoStudio's debugger speaks:
//
//   child stdin   <- line commands:
//     continue | next | stepIn | stepOut | pause
//     break <path>:<line>[\t<condition>]   clear <path>:<line>
//     runTo <path>:<line>                  eval <expression>
//     set <name> = <expression>            breakOnError on|off
//     quit
//   child stdout  <- program output (raw lines)
//   child stderr  <- @@RODEBUG <json> events:
//     stopped {reason,file,line,stack,variables}
//     eval {ok,value,type,error}   setResult {ok,name,value?,error}
//     log {file,line,message}      stack {stack}   variables {variables}
//     breakOnError {enabled}
//
// Breakpoints that must exist before the first statement runs, plus the
// entry pause, are handed over through the environment
// (ROSTUDIO_DEBUG_BREAKPOINTS / _STOP_ON_ENTRY / _BREAK_ON_ERROR) --
// the same handshake RoStudio uses. The child is always spawned with
// stop-on-entry so execution is held deterministically until VS Code
// sends its breakpoints and configurationDone.
import * as cp from 'child_process';
import * as fs from 'fs';
import * as path from 'path';
import * as readline from 'readline';

interface Bp {
    line: number;
    condition?: string;
}

interface FrameInfo {
    name: string;
    file: string;
    line: number;
}

interface VarInfo {
    name: string;
    type?: string;
    value: string;
}

interface EvalReply {
    ok: boolean;
    value?: string;
    type?: string;
    error?: string;
    name?: string;
}

const TOP_SCOPE = 1000;

class RolangDebugAdapter {
    private seq = 0;
    private child: cp.ChildProcess | undefined;
    private childExited = false;
    private terminatedSent = false;
    private disconnecting = false;
    private stopOnEntry = true;
    private configDone = false;
    private bufferedStopped: Record<string, unknown> | undefined;
    private forwardedAnyStop = false;
    private breakpoints = new Map<string, Map<number, Bp>>();
    private stack: FrameInfo[] = [];
    private variables: VarInfo[] = [];
    private pending: Array<(r: EvalReply) => void> = [];
    private outBuf = Buffer.alloc(0);

    // ------------------------------------------------------------ DAP wire
    private send(obj: Record<string, unknown>): void {
        const body = JSON.stringify(obj);
        process.stdout.write(`Content-Length: ${Buffer.byteLength(body)}\r\n\r\n${body}`);
    }

    private sendResponse(req: any, body?: unknown, message?: string): void {
        const resp: Record<string, unknown> = {
            seq: ++this.seq,
            type: 'response',
            request_seq: req.seq,
            command: req.command,
            success: !message,
        };
        if (message) { resp.message = message; }
        if (body !== undefined) { resp.body = body; }
        this.send(resp);
    }

    private sendEvent(event: string, body?: unknown): void {
        const ev: Record<string, unknown> = { seq: ++this.seq, type: 'event', event };
        if (body !== undefined) { ev.body = body; }
        this.send(ev);
    }

    private readLoop(): void {
        process.stdin.on('data', (chunk: Buffer) => {
            this.outBuf = Buffer.concat([this.outBuf, chunk]);
            for (;;) {
                const headerEnd = this.outBuf.indexOf('\r\n\r\n');
                if (headerEnd < 0) { return; }
                const header = this.outBuf.subarray(0, headerEnd).toString('utf8');
                const match = /Content-Length:\s*(\d+)/i.exec(header);
                if (!match) { return; }
                const len = parseInt(match[1], 10);
                const start = headerEnd + 4;
                if (this.outBuf.length < start + len) { return; }
                const body = this.outBuf.subarray(start, start + len).toString('utf8');
                this.outBuf = this.outBuf.subarray(start + len);
                try {
                    void this.handleRequest(JSON.parse(body));
                } catch {
                    // ignore malformed input
                }
            }
        });
    }

    // ------------------------------------------------------------ requests
    private async handleRequest(req: any): Promise<void> {
        const command = String(req.command ?? '');
        const args = (req.arguments ?? {}) as Record<string, any>;
        try {
            switch (command) {
                case 'initialize':
                    this.sendResponse(req, {
                        supportsConfigurationDoneRequest: true,
                        supportsConditionalBreakpoints: true,
                        supportsLogPoints: true,
                        supportsEvaluateForHovers: true,
                        supportTerminateDebuggee: true,
                    });
                    break;
                case 'launch':
                case 'attach':
                    this.launch(req, args);
                    break;
                case 'setBreakpoints':
                    this.sendResponse(req, { breakpoints: this.applyBreakpoints(args) });
                    break;
                case 'configurationDone':
                    this.configurationDone();
                    this.sendResponse(req);
                    break;
                case 'threads':
                    this.sendResponse(req, { threads: [{ id: 1, name: 'main' }] });
                    break;
                case 'stackTrace':
                    this.sendResponse(req, this.stackTrace(args));
                    break;
                case 'scopes':
                    this.sendResponse(req, {
                        scopes: [{ name: 'Locals', variablesReference: TOP_SCOPE, expensive: false }],
                    });
                    break;
                case 'variables':
                    this.sendResponse(req, { variables: this.variableList(args) });
                    break;
                case 'setVariable': {
                    const reply = await this.enqueueCommand(`set ${String(args.name)} = ${String(args.value)}`);
                    if (reply.ok) {
                        this.sendResponse(req, { value: reply.value ?? String(args.value), type: reply.type ?? '' });
                    } else {
                        this.sendResponse(req, undefined, reply.error ?? 'set variable failed');
                    }
                    break;
                }
                case 'evaluate': {
                    const reply = await this.enqueueCommand(`eval ${String(args.expression ?? '')}`);
                    if (reply.ok) {
                        this.sendResponse(req, {
                            result: reply.value ?? '',
                            type: reply.type ?? '',
                            variablesReference: 0,
                        });
                    } else {
                        this.sendResponse(req, undefined, reply.error ?? 'evaluation failed');
                    }
                    break;
                }
                case 'continue':
                    this.sendChild('continue');
                    this.sendResponse(req, { allThreadsContinued: true });
                    break;
                case 'next':
                    this.sendChild('next');
                    this.sendResponse(req);
                    break;
                case 'stepIn':
                    this.sendChild('stepIn');
                    this.sendResponse(req);
                    break;
                case 'stepInTargets':
                    this.sendResponse(req, { targets: [] });
                    break;
                case 'stepOut':
                    this.sendChild('stepOut');
                    this.sendResponse(req);
                    break;
                case 'pause':
                    this.sendChild('pause');
                    this.sendResponse(req);
                    break;
                case 'disconnect':
                    this.disconnecting = true;
                    this.sendChild('quit');
                    this.sendResponse(req);
                    setTimeout(() => process.exit(0), 150);
                    break;
                default:
                    this.sendResponse(req, undefined, `unsupported request: ${command}`);
                    break;
            }
        } catch (err) {
            this.sendResponse(req, undefined, err instanceof Error ? err.message : String(err));
        }
    }

    // ------------------------------------------------------------ lifecycle
    private launch(req: any, args: Record<string, any>): void {
        const program = String(args.program ?? '');
        if (!program) {
            this.sendResponse(req, undefined, 'RoLang debug: launch config has no "program" (path to a .ro file).');
            return;
        }
        const rolangPath = String(args.rolangPath ?? 'rolang');
        const cwd = String(args.cwd ?? process.cwd());
        const env: NodeJS.ProcessEnv = { ...process.env };
        if (args.env && typeof args.env === 'object') {
            for (const [k, v] of Object.entries(args.env as Record<string, unknown>)) {
                env[k] = String(v);
            }
        }
        env['ROSTUDIO_DEBUG_BREAKPOINTS'] = this.envBreakpointSpec();
        env['ROSTUDIO_DEBUG_STOP_ON_ENTRY'] = '1';
        env['ROSTUDIO_DEBUG_BREAK_ON_ERROR'] = args.breakOnError ? '1' : '0';
        this.stopOnEntry = args.stopOnEntry !== false;

        const absProgram = path.isAbsolute(program) ? program : path.resolve(cwd, program);
        this.child = cp.spawn(rolangPath, ['debug', absProgram], { cwd, env });
        this.childExited = false;
        this.terminatedSent = false;

        const outLines = readline.createInterface({ input: this.child.stdout! });
        outLines.on('line', (line) => {
            if (line.length > 0) {
                this.sendEvent('output', { category: 'stdout', output: line + '\n' });
            }
        });
        const errLines = readline.createInterface({ input: this.child.stderr! });
        errLines.on('line', (line) => this.onChildStderrLine(line));

        this.child.on('error', (err) => {
            this.sendEvent('output', { category: 'stderr', output: `RoLang debug: could not start ${rolangPath} (${err.message}).\n` });
            this.terminate();
        });
        this.child.on('exit', (code) => {
            this.childExited = true;
            if (!this.disconnecting) {
                this.sendEvent('exited', { exitCode: code ?? 0 });
            }
            this.terminate();
        });

        this.sendResponse(req);
    }

    private terminate(): void {
        if (this.terminatedSent) { return; }
        this.terminatedSent = true;
        // Fail anything still waiting on the child.
        for (const resolve of this.pending.splice(0)) {
            resolve({ ok: false, error: 'debuggee exited' });
        }
        this.sendEvent('terminated', {});
    }

    private configurationDone(): void {
        this.configDone = true;
        const stopped = this.bufferedStopped;
        this.bufferedStopped = undefined;
        if (!stopped) { return; }
        if (this.stopOnEntry) {
            this.forwardStopped(stopped, 'entry');
        } else {
            this.sendChild('continue');
        }
    }

    private disconnect(): void {
        this.disconnecting = true;
        try { this.child?.kill(); } catch { /* ignore */ }
    }

    // ------------------------------------------------------------ child I/O
    private sendChild(command: string): void {
        const stdin = this.child?.stdin;
        if (stdin && !this.childExited && stdin.writable) {
            try { stdin.write(command + '\n'); } catch { /* child gone */ }
        }
    }

    private enqueueCommand(command: string): Promise<EvalReply> {
        return new Promise((resolve) => {
            this.pending.push(resolve);
            this.sendChild(command);
        });
    }

    private onChildStderrLine(line: string): void {
        if (!line.startsWith('@@RODEBUG ')) {
            if (line.trim().length > 0) {
                this.sendEvent('output', { category: 'stderr', output: line + '\n' });
            }
            return;
        }
        let msg: Record<string, any>;
        try {
            msg = JSON.parse(line.slice('@@RODEBUG '.length)) as Record<string, any>;
        } catch {
            return;
        }
        switch (msg.event) {
            case 'stopped':
                this.onStopped(msg);
                break;
            case 'eval':
            case 'setResult': {
                const resolve = this.pending.shift();
                if (resolve) {
                    resolve({
                        ok: msg.ok === true,
                        value: typeof msg.value === 'string' ? msg.value : undefined,
                        type: typeof msg.type === 'string' ? msg.type : undefined,
                        error: typeof msg.error === 'string' ? msg.error : undefined,
                        name: typeof msg.name === 'string' ? msg.name : undefined,
                    });
                }
                break;
            }
            case 'log':
                this.sendEvent('output', {
                    category: 'console',
                    output: `[${path.basename(String(msg.file ?? ''))}:${String(msg.line ?? '')}] ${String(msg.message ?? '')}\n`,
                });
                break;
            case 'stack':
                if (Array.isArray(msg.stack)) { this.stack = msg.stack as FrameInfo[]; }
                break;
            case 'variables':
                if (Array.isArray(msg.variables)) { this.variables = msg.variables as VarInfo[]; }
                break;
            default:
                break;
        }
    }

    private onStopped(msg: Record<string, any>): void {
        if (Array.isArray(msg.stack)) { this.stack = msg.stack as FrameInfo[]; }
        if (Array.isArray(msg.variables)) { this.variables = msg.variables as VarInfo[]; }
        if (!this.configDone) {
            // The entry pause lands before configurationDone; hold it so
            // stopOnEntry can be honored exactly like the native debugger.
            this.bufferedStopped = msg;
            return;
        }
        this.forwardStopped(msg);
    }

    private forwardStopped(msg: Record<string, any>, forcedReason?: string): void {
        const raw = forcedReason ?? String(msg.reason ?? 'pause');
        let reason = 'pause';
        if (raw === 'entry' || raw === 'breakpoint' || raw === 'exception') {
            reason = raw;
        } else if (raw === 'step') {
            // The child is always spawned held at the entry pause, so the
            // first forwarded step-stop under stopOnEntry IS the entry stop
            // (it can arrive after configurationDone).
            reason = this.stopOnEntry && !this.forwardedAnyStop ? 'entry' : 'step';
        }
        this.forwardedAnyStop = true;
        this.sendEvent('stopped', {
            reason,
            description: forcedReason === 'entry' ? 'Entry pause' : undefined,
            threadId: 1,
            allThreadsStopped: true,
            preserveFocusHint: false,
        });
    }

    // ------------------------------------------------------------ breakpoints
    private canonical(p: string): string {
        try { return fs.realpathSync(p); } catch { return p; }
    }

    private envBreakpointSpec(): string {
        const parts: string[] = [];
        for (const [file, lines] of this.breakpoints) {
            for (const bp of lines.values()) {
                parts.push(`${file}:${bp.line}` + (bp.condition ? `\t${bp.condition}` : ''));
            }
        }
        return parts.join('\n');
    }

    private applyBreakpoints(args: Record<string, any>): any[] {
        const sourcePath = String(args.source?.path ?? '');
        const requested = new Map<number, Bp>();
        const list = Array.isArray(args.breakpoints) ? args.breakpoints : [];
        for (const b of list as any[]) {
            const line = Number(b.line);
            if (!Number.isFinite(line) || line <= 0) { continue; }
            let condition: string | undefined;
            if (typeof b.condition === 'string' && b.condition.length > 0) {
                condition = b.condition;
            } else if (typeof b.logMessage === 'string' && b.logMessage.length > 0) {
                condition = `log:${b.logMessage}`;
            }
            requested.set(line, { line, condition });
        }

        const key = this.canonical(sourcePath);
        const previous = this.breakpoints.get(sourcePath) ?? this.breakpoints.get(key);
        if (previous) {
            for (const [line, old] of [...previous.entries()]) {
                const next = requested.get(line);
                if (!next || next.condition !== old.condition) {
                    this.sendChild(`clear ${key}:${line}`);
                }
            }
        } else {
            // Entries may have been recorded under the non-canonical path
            // in the env spec; clear by the exact stored file string.
            for (const [file, lines] of this.breakpoints) {
                if (this.canonical(file) === key) {
                    for (const line of lines.keys()) {
                        if (!requested.has(line)) { this.sendChild(`clear ${file}:${line}`); }
                    }
                }
            }
        }
        for (const bp of requested.values()) {
            const old = previous?.get(bp.line);
            if (!old || old.condition !== bp.condition) {
                this.sendChild(`break ${key}:${bp.line}` + (bp.condition ? `\t${bp.condition}` : ''));
            }
        }
        if (requested.size > 0) {
            this.breakpoints.set(key, requested);
        } else {
            this.breakpoints.delete(sourcePath);
            this.breakpoints.delete(key);
        }

        const name = path.basename(sourcePath);
        return list.map((b: any) => ({
            verified: true,
            line: Number(b.line),
            source: { name, path: sourcePath },
        }));
    }

    // ------------------------------------------------------------ stack/vars
    private stackTrace(_args: Record<string, any>): Record<string, unknown> {
        const frames = this.stack
            .filter((f) => f.name !== '<top>')
            .map((f, i) => ({
                id: i + 1,
                name: f.name,
                source: { name: path.basename(f.file), path: f.file },
                line: f.line,
                column: 1,
            }));
        return { stackFrames: frames, totalFrames: frames.length };
    }

    private variableList(args: Record<string, any>): any[] {
        if (Number(args.variablesReference) !== TOP_SCOPE) { return []; }
        return this.variables.map((v) => ({
            name: v.name,
            value: v.value,
            type: v.type ?? '',
            evaluateName: v.name,
            variablesReference: 0,
        }));
    }

    run(): void {
        this.readLoop();
        process.on('SIGTERM', () => { this.disconnect(); process.exit(0); });
        process.on('SIGINT', () => { this.disconnect(); process.exit(0); });
    }
}

new RolangDebugAdapter().run();
