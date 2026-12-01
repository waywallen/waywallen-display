// Run with: node --test extensions/gnome/tests/windowManager.test.mjs
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

const APP_ID = 'io.github.waywallen.WaywallenRenderer';

class Signals {
    handlers = new Map();
    nextId = 1;
    connect(name, callback) {
        const id = this.nextId++;
        this.handlers.set(id, {name, callback});
        return id;
    }
    connect_after(name, callback) { return this.connect(name, callback); }
    disconnect(id) { assert.ok(this.handlers.delete(id)); }
    emit(name, ...args) {
        for (const [id, handler] of [...this.handlers]) {
            if (this.handlers.has(id) && handler.name === name)
                handler.callback(this, ...args);
        }
    }
}

class Actor extends Signals {
    children = [];
    parent = null;
    disposed = false;
    transitionsCleared = 0;
    visible = true;
    constructor(props = {}) {
        super();
        Object.assign(this, props);
    }
    get_parent() { return this.parent; }
    get_last_child() { return this.children[this.children.length - 1] ?? null; }
    get_meta_window() { return this.meta_window ?? null; }
    add_child(child) {
        child.parent = this;
        this.children.push(child);
        this.emit('notify::last-child');
    }
    set_child_above_sibling(child, sibling) {
        assert.equal(sibling, null);
        const idx = this.children.indexOf(child);
        assert.ok(idx >= 0);
        this.children.splice(idx, 1);
        this.children.push(child);
        this.emit('notify::last-child');
    }
    remove_all_transitions() {
        assert.ok(!this.disposed);
        this.transitionsCleared++;
    }
    destroy() {
        assert.ok(!this.disposed, 'actor destroyed twice');
        this.emit('destroy');
        for (const child of [...this.children])
            child.destroy();
        if (this.parent) {
            const idx = this.parent.children.indexOf(this);
            if (idx >= 0) {
                this.parent.children.splice(idx, 1);
                this.parent.emit('notify::last-child');
            }
            this.parent = null;
        }
        this.handlers.clear();
        this.disposed = true;
    }
}

class MetaWindow extends Signals {
    minimized = false;
    skip_taskbar = false;
    above = false;
    title = '';
    moves = [];
    lowerCount = 0;
    actor = null;
    constructor(actor, title = '') {
        super();
        this.actor = actor;
        if (actor)
            actor.meta_window = this;
        this.title = title;
    }
    get_compositor_private() { return this.actor; }
    showing_on_its_workspace() { return !this.minimized && Boolean(this.actor?.visible); }
    minimize() {
        assert.ok(!this.skip_taskbar, 'cannot minimize while skip_taskbar is set');
        this.minimized = true;
        this.emit('notify::minimized');
    }
    lower() { this.lowerCount++; }
    unmake_above() { this.above = false; }
    move_frame(_userOp, x, y) { this.moves.push([x, y]); }
}

function setup({windows = []} = {}) {
    const idles = new Map();
    let nextIdle = 1;
    const skipped = [];
    const GLib = {
        PRIORITY_DEFAULT: 0,
        SOURCE_REMOVE: false,
        idle_add(_priority, callback) {
            const id = nextIdle++;
            idles.set(id, callback);
            return id;
        },
        source_remove(id) { assert.ok(idles.delete(id)); },
    };
    const display = Object.assign(new Signals(), {
        list_all_windows: () => windows,
    });
    const window_manager = new Signals();
    const Main = {
        wm: {
            skipNextEffect(actor) { skipped.push(actor); },
        },
    };
    const source = readFileSync(new URL('../extension/windowManager.js', import.meta.url), 'utf8')
        .replace(/^import .*;\n/gm, '')
        .replace('export class WindowManager', 'class WindowManager');
    const WindowManager = vm.runInNewContext(`${source}\nWindowManager`, {
        Clutter: {Actor},
        GLib,
        Main,
        Wallpaper: {APPLICATION_ID: APP_ID},
        global: {display, window_manager},
    });
    return {
        WindowManager, display, window_manager, skipped, idles,
        flush() {
            for (const [id, callback] of [...idles]) {
                if (idles.delete(id))
                    assert.equal(callback(), GLib.SOURCE_REMOVE);
            }
        },
    };
}

function rendererTitle(overrides = {}) {
    const state = {
        keepAtBottom: true,
        keepMinimized: true,
        keepPosition: true,
        position: [0, 0],
        presentationReady: true,
        ...overrides,
    };
    return `@${APP_ID}!${JSON.stringify(state)}|0`;
}

function makeLauncher(owned) {
    return {
        ownsWindow: win => owned.has(win),
        setWindowListVisible: (win, visible) => { win.skip_taskbar = !visible; },
    };
}

test('window-created and map skip shell transitions and keep scanout blocker as last child', () => {
    const s = setup();
    const mgr = new s.WindowManager();
    mgr.enable();

    const surfaceContainer = new Actor({name: 'surface_container'});
    const actor = new Actor();
    actor.add_child(surfaceContainer);
    const win = new MetaWindow(actor, rendererTitle());
    const owned = new Set([win]);
    mgr.setLauncher(makeLauncher(owned));

    s.display.emit('window-created', win);
    assert.deepEqual(s.skipped, [actor]);

    s.window_manager.emit('map', actor);
    assert.deepEqual(s.skipped, [actor]);
    assert.equal(actor.transitionsCleared, 0);
    assert.equal(win.minimized, false);
    assert.equal(win.skip_taskbar, false);
    assert.equal(win.moves.length, 0);
    assert.notEqual(actor.get_last_child(), surfaceContainer);
    assert.equal(actor.get_last_child().name, 'waywallen-scanout-blocker');
    assert.equal(actor.get_last_child().visible, false);
    assert.equal(actor.get_last_child().width, 0);
    assert.equal(actor.get_last_child().height, 0);

    s.window_manager.emit('map', actor);
    win.emit('notify::title');
    assert.equal(s.idles.size, 1);
    s.flush();
    assert.deepEqual(s.skipped, [actor, actor]);
    assert.equal(actor.transitionsCleared, 1);
    assert.equal(win.minimized, true);
    assert.equal(win.skip_taskbar, true);
    assert.equal(s.idles.size, 0);

    // Late surface/subsurface additions must never leave surface_container on top.
    const lateSubsurface = new Actor({name: 'subsurface'});
    actor.add_child(lateSubsurface);
    assert.equal(actor.get_last_child().name, 'waywallen-scanout-blocker');

    // Re-unminimizing clears transitions and skips minimize animation again.
    win.minimized = false;
    win.emit('notify::minimized');
    assert.equal(win.minimized, false);
    s.flush();
    assert.equal(win.minimized, true);
    assert.equal(actor.transitionsCleared, 2);
    assert.equal(s.skipped.length, 3);

    win.emit('position-changed');
    assert.equal(s.idles.size, 1);
    mgr.disable();
    assert.equal(s.idles.size, 0);
    assert.equal(actor.get_last_child(), lateSubsurface);
    assert.equal(win.handlers.size, 0);
    assert.equal(actor.handlers.size, 0);
    assert.equal(s.display.handlers.size, 0);
    assert.equal(s.window_manager.handlers.size, 0);
});

test('already-mapped renderer window is adopted by setLauncher and cleaned on unmanaged', () => {
    const surfaceContainer = new Actor({name: 'surface_container'});
    const actor = new Actor();
    actor.add_child(surfaceContainer);
    const win = new MetaWindow(actor, rendererTitle());

    const s = setup({windows: [win]});
    const mgr = new s.WindowManager();
    mgr.enable();

    // Adopted via title match on enable().
    assert.equal(win.minimized, false);
    assert.equal(actor.get_last_child().name, 'waywallen-scanout-blocker');

    // Re-attaching launcher preserves tracking without duplicating blocker.
    const launcher = makeLauncher(new Set([win]));
    mgr.setLauncher(launcher);
    assert.equal(actor.children.filter(c => c.name === 'waywallen-scanout-blocker').length, 1);
    assert.equal(s.idles.size, 1);
    s.flush();
    assert.equal(win.minimized, true);
    assert.equal(win.skip_taskbar, true);

    win.emit('notify::title');
    assert.equal(s.idles.size, 1);
    win.emit('unmanaged');
    assert.equal(s.idles.size, 0);
    assert.equal(win.handlers.size, 0);
    assert.equal(actor.handlers.size, 0);
    assert.equal(actor.get_last_child(), surfaceContainer);

    mgr.disable();
});

test('unrelated client windows are left untouched', () => {
    const s = setup();
    const mgr = new s.WindowManager();
    mgr.enable();
    mgr.setLauncher(makeLauncher(new Set()));

    const surfaceContainer = new Actor({name: 'surface_container'});
    const actor = new Actor();
    actor.add_child(surfaceContainer);
    const win = new MetaWindow(actor, 'Firefox');

    s.display.emit('window-created', win);
    s.window_manager.emit('map', actor);

    assert.equal(s.skipped.length, 0);
    assert.equal(win.minimized, false);
    assert.equal(actor.get_last_child(), surfaceContainer);
    assert.equal(win.handlers.size, 0);
    assert.equal(actor.handlers.size, 0);
    assert.equal(s.idles.size, 0);

    mgr.disable();
});

test('actor destruction before disable does not crash or leak', () => {
    const s = setup();
    const mgr = new s.WindowManager();
    mgr.enable();

    const actor = new Actor();
    actor.add_child(new Actor({name: 'surface_container'}));
    const win = new MetaWindow(actor, rendererTitle());
    mgr.setLauncher(makeLauncher(new Set([win])));

    s.window_manager.emit('map', actor);
    assert.equal(actor.get_last_child().name, 'waywallen-scanout-blocker');
    assert.equal(s.idles.size, 1);

    win.actor = null;
    s.flush();
    assert.equal(win.minimized, false);
    win.actor = actor;
    s.window_manager.emit('map', actor);
    assert.equal(s.idles.size, 1);

    actor.destroy();
    assert.equal(s.idles.size, 0);
    s.flush();
    assert.equal(win.minimized, false);
    mgr.disable();
    assert.equal(win.handlers.size, 0);
});

test('window matched via launcher ownership before title update minimizes safely', () => {
    const s = setup();
    const mgr = new s.WindowManager();
    mgr.enable();

    const surfaceContainer = new Actor({name: 'surface_container'});
    const actor = new Actor();
    actor.add_child(surfaceContainer);
    const win = new MetaWindow(actor, '');
    mgr.setLauncher(makeLauncher(new Set([win])));

    s.display.emit('window-created', win);
    assert.deepEqual(s.skipped, [actor]);

    s.window_manager.emit('map', actor);
    assert.equal(win.skip_taskbar, false);
    assert.equal(win.minimized, false);
    assert.equal(actor.get_last_child().name, 'waywallen-scanout-blocker');
    s.flush();
    assert.equal(win.skip_taskbar, true);
    assert.equal(win.minimized, false);

    win.title = rendererTitle();
    win.emit('notify::title');
    assert.equal(win.minimized, false);
    s.flush();
    assert.equal(win.minimized, true);
    assert.equal(win.skip_taskbar, true);
    assert.deepEqual(s.skipped, [actor, actor]);

    mgr.disable();
});
