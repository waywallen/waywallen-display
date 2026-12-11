// Run with: node --test extensions/gnome/tests/launcher.test.mjs
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

function setup() {
    const source = readFileSync(new URL('../extension/launcher.js', import.meta.url), 'utf8')
        .replace(/^import .*;\n/gm, '')
        .replace('export class LaunchSubprocess', 'class LaunchSubprocess');
    class Bytes {
        constructor(data) { this.line = new TextDecoder().decode(data); }
    }
    const Launcher = vm.runInNewContext(`${source}\nLaunchSubprocess`, {
        Config: {PACKAGE_VERSION: '51.0'},
        Gio: {
            SubprocessFlags: {NONE: 0, STDIN_PIPE: 1, STDOUT_PIPE: 2, STDERR_PIPE: 4},
            Cancellable: class {},
            SubprocessLauncher: class {},
        },
        GLib: {Bytes, PRIORITY_DEFAULT: 0, getenv: () => 'wayland-0'},
        Meta: {},
        TextEncoder,
    });
    const launcher = new Launcher();
    const writes = [];
    let complete = null;
    const stream = {
        write_bytes_async(bytes, _priority, _cancellable, callback) {
            assert.equal(complete, null, 'only one write may be in flight');
            writes.push(bytes.line);
            complete = callback;
        },
        write_bytes_finish(res) {
            if (res instanceof Error)
                throw res;
        },
    };
    launcher._stdinStream = stream;
    const finish = res => {
        const callback = complete;
        complete = null;
        callback(stream, res);
    };
    return {
        launcher, writes, finish,
        drain() { while (complete) finish(); },
    };
}

test('a stalled renderer keeps the latest motion and the order of other lines', () => {
    const s = setup();
    for (const line of ['M 0 0 1\n', 'M 1 0 2\n', 'M 2 0 3\n', 'B 2 0 272 1 4\n', 'M 3 0 5\n', 'M 4 0 6\n'])
        s.launcher.writeStdin(line);
    assert.deepEqual(s.writes, ['M 0 0 1\n']);
    s.drain();
    assert.deepEqual(s.writes, ['M 0 0 1\n', 'M 2 0 3\n', 'B 2 0 272 1 4\n', 'M 4 0 6\n']);
});

test('a full queue drops pointer input but keeps control lines', () => {
    const s = setup();
    for (let i = 0; i < 1000; i++)
        s.launcher.writeStdin(`A 0 0 0 1 ${i}\n`);
    s.launcher.writeStdin('W 0 0 4\n');
    s.launcher.writeStdin('R 0 0 7\n');
    s.drain();
    assert.equal(s.writes.length, 1 + 256 + 2);
    assert.deepEqual(s.writes.slice(-2), ['W 0 0 4\n', 'R 0 0 7\n']);
});

test('a failed write discards the queue and stops writing', () => {
    const s = setup();
    s.launcher.writeStdin('W 0 0 1\n');
    s.launcher.writeStdin('W 0 0 2\n');
    s.finish(new Error('broken pipe'));
    s.launcher.writeStdin('W 0 0 3\n');
    assert.deepEqual(s.writes, ['W 0 0 1\n']);
});
