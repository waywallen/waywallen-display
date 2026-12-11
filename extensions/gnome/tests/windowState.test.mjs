import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

class Signals {
    handlers = new Map();
    nextId = 1;
    connect(name, callback) {
        const id = this.nextId++;
        this.handlers.set(id, {name, callback});
        return id;
    }
    get_frame_rect() { return {x: 0, y: 0, width: 0, height: 0}; }
    connect_after(name, callback) { return this.connect(name, callback); }
    disconnect(id) { assert.ok(this.handlers.delete(id)); }
    emit(name) {
        for (const handler of this.handlers.values()) {
            if (handler.name === name)
                handler.callback();
        }
    }
}

function setup() {
    const timers = new Map();
    let nextTimer = 1;
    const windows = [];
    const geometries = [{x: -1920, y: 0}, {x: 0, y: 0}];
    const global = {
        window_manager: new Signals(),
        display: Object.assign(new Signals(), {
            get_n_monitors: () => geometries.length,
            get_monitor_geometry: index => geometries[index],
        }),
        workspace_manager: Object.assign(new Signals(), {
            get_active_workspace: () => ({
                list_windows: () => windows,
                // 32 px top panel.
                get_work_area_for_monitor: index => ({
                    x: geometries[index].x, y: 32, width: 1920, height: 1048,
                }),
            }),
        }),
    };
    const Main = {overview: Object.assign(new Signals(), {visible: false}), layoutManager: new Signals()};
    const GLib = {
        PRIORITY_DEFAULT: 0, SOURCE_REMOVE: false,
        timeout_add(_priority, _delay, callback) {
            const id = nextTimer++;
            timers.set(id, callback);
            return id;
        },
        source_remove(id) { timers.delete(id); },
    };
    const source = readFileSync(new URL('../extension/windowState.js', import.meta.url), 'utf8')
        .replace(/^import .*;\n/gm, '')
        .replace('export class WindowStateMonitor', 'class WindowStateMonitor');
    const exclusions = readFileSync(new URL('../extension/windowExclusions.js', import.meta.url), 'utf8')
        .replace(/^import .*;\n/gm, '')
        .replace('export class WindowExclusions', 'class WindowExclusions');
    const Monitor = vm.runInNewContext(`${exclusions}\n${source}\nWindowStateMonitor`, {
        Main, GLib, global, Meta: {WindowType: {NORMAL: 0}}, Wallpaper: {APPLICATION_ID: 'wallpaper'},
    });
    const lines = [];
    const settings = Object.assign(new Signals(), {get_boolean: key => settings[key], 'overview-autopause': true, 'overview-pause': false});
    const monitor = new Monitor(settings);
    monitor.enable();
    monitor.setLauncher({running: true, writeStdin: line => lines.push(line.trim())});
    return {
        settings, monitor, global, Main, windows, geometries, lines, timers,
        flush() {
            for (const [id, callback] of [...timers]) {
                timers.delete(id);
                assert.equal(callback(), false);
            }
            return lines.splice(0);
        },
    };
}

test('maximized windows and monitor transfers only affect their own output', () => {
    const s = setup();
    let output = 0;
    s.windows.push(Object.assign(new Signals(), {
        showing_on_its_workspace: () => true,
        get_window_type: () => 0,
        get_monitor: () => output,
        has_focus: () => true,
        is_maximized: () => true,
    }));
    assert.deepEqual(s.flush(), ['W -1920 0 7', 'W 0 0 0']);
    // Moving a maximized window may change neither its size nor keyboard focus.
    output = 1;
    s.global.display.emit('window-left-monitor');
    s.global.display.emit('window-entered-monitor');
    assert.deepEqual(s.flush(), ['W -1920 0 0', 'W 0 0 7']);

    s.Main.overview.visible = true;
    s.Main.overview.emit('showing');
    assert.deepEqual(s.flush(), []);
    s.Main.overview.visible = false;
    s.Main.overview.emit('hidden');
    assert.deepEqual(s.flush(), []);
    s.monitor.disable();
    assert.equal(s.global.display.handlers.size, 0);
    assert.equal(s.Main.layoutManager.handlers.size, 0);
    assert.equal(s.timers.size, 0);
});

for (const fullscreen of [false, true]) {
    test(`${fullscreen ? 'fullscreen' : 'maximized'} windows follow the active workspace in overview`, () => {
        const s = setup();
        let visible = true;
        const window = Object.assign(new Signals(), {
            showing_on_its_workspace: () => visible,
            get_window_type: () => 0,
            get_monitor: () => 0,
            has_focus: () => false,
            is_maximized: () => true,
            fullscreen,
        });
        const flags = fullscreen ? 9 : 5;
        s.windows.push(window);
        assert.deepEqual(s.flush(), [`W -1920 0 ${flags}`, 'W 0 0 0']);

        s.Main.overview.visible = true;
        s.Main.overview.emit('showing');
        assert.deepEqual(s.flush(), []);
        s.windows.length = 0;
        s.global.workspace_manager.emit('active-workspace-changed');
        assert.deepEqual(s.flush(), ['W -1920 0 0']);
        assert.equal(window.handlers.size, 0);
        s.windows.push(window);
        s.global.workspace_manager.emit('active-workspace-changed');
        assert.deepEqual(s.flush(), [`W -1920 0 ${flags}`]);

        visible = false;
        s.global.window_manager.emit('minimize');
        assert.deepEqual(s.flush(), ['W -1920 0 0']);
        visible = true;
        s.global.window_manager.emit('unminimize');
        assert.deepEqual(s.flush(), [`W -1920 0 ${flags}`]);
        window.fullscreen = false;
        window.is_maximized = () => false;
        s.global.window_manager.emit('size-change');
        assert.deepEqual(s.flush(), ['W -1920 0 1']);
        s.Main.overview.visible = false;
        s.Main.overview.emit('hidden');
        assert.deepEqual(s.flush(), []);
        s.monitor.disable();
        assert.equal(window.handlers.size, 0);
        assert.equal(s.timers.size, 0);
    });
}

test('overview-pause reports every output as fullscreen while the overview is open', () => {
    const s = setup();
    s.settings['overview-pause'] = true;
    assert.deepEqual(s.flush(), ['W -1920 0 0', 'W 0 0 0']);
    s.Main.overview.visible = true;
    s.Main.overview.emit('showing');
    assert.deepEqual(s.lines.splice(0), ['W -1920 0 9', 'W 0 0 9']);
    s.Main.overview.visible = false;
    s.Main.overview.emit('hidden');
    assert.deepEqual(s.flush(), ['W -1920 0 0', 'W 0 0 0']);
    s.monitor.disable();
    assert.equal(s.settings.handlers.size, 0);
});

test('monitor layout changes resend unchanged window flags at the new geometry', () => {
    const s = setup();
    assert.deepEqual(s.flush(), ['W -1920 0 0', 'W 0 0 0']);
    s.geometries[0] = {x: 1920, y: 0};
    s.Main.layoutManager.emit('monitors-changed');
    assert.deepEqual(s.flush(), ['W 1920 0 0', 'W 0 0 0']);
    s.monitor.disable();
});

test('desktop visibility and overview exclusions preserve generations and metadata tracking', () => {
    const s = setup();
    let visible = true;
    let applicationId = 'editor';
    const window = Object.assign(new Signals(), {
        showing_on_its_workspace: () => visible,
        get_window_type: () => 0,
        get_monitor: () => 0,
        has_focus: () => true,
        is_maximized: () => true,
        get_gtk_application_id: () => applicationId,
    });
    s.windows.push(window);
    assert.deepEqual(s.flush(), ['W -1920 0 7', 'W 0 0 0']);
    s.monitor.applyConfig(s.geometries[0], {
        generation: 9, applicationIds: ['ignored'], titles: [],
    });
    assert.deepEqual(s.flush(), ['W -1920 0 7 9', 'W 0 0 0']);

    visible = false;
    s.global.workspace_manager.emit('showing-desktop-changed');
    assert.deepEqual(s.flush(), ['W -1920 0 0 9']);
    visible = true;
    s.global.workspace_manager.emit('showing-desktop-changed');
    assert.deepEqual(s.flush(), ['W -1920 0 7 9']);

    s.Main.overview.visible = true;
    s.Main.overview.emit('showing');
    assert.deepEqual(s.flush(), []);
    assert.equal(window.handlers.size, 5);
    applicationId = 'ignored';
    window.emit('notify::gtk-application-id');
    assert.deepEqual(s.flush(), ['W -1920 0 0 9']);
    s.Main.overview.visible = false;
    s.Main.overview.emit('hidden');
    assert.deepEqual(s.flush(), []);
    applicationId = 'editor';
    window.emit('notify::gtk-application-id');
    assert.deepEqual(s.flush(), ['W -1920 0 7 9']);
    s.monitor.disable();
    assert.equal(window.handlers.size, 0);
});

test('overview pause setting updates window state immediately', () => {
    const s = setup();
    s.windows.push(Object.assign(new Signals(), {
        showing_on_its_workspace: () => true,
        get_window_type: () => 0,
        get_monitor: () => 0,
        has_focus: () => true,
        is_maximized: () => true,
    }));
    assert.deepEqual(s.flush(), ['W -1920 0 7', 'W 0 0 0']);
    s.Main.overview.visible = true;
    s.Main.overview.emit('showing');
    assert.deepEqual(s.flush(), []);
    s.settings['overview-autopause'] = false;
    s.settings.emit('changed::overview-autopause');
    assert.deepEqual(s.flush(), ['W -1920 0 0']);
    s.settings['overview-autopause'] = true;
    s.settings.emit('changed::overview-autopause');
    assert.deepEqual(s.flush(), ['W -1920 0 7']);
    s.settings['overview-autopause'] = false;
    s.Main.overview.visible = false;
    s.Main.overview.emit('hidden');
    assert.deepEqual(s.flush(), []);
    s.monitor.disable();
    assert.equal(s.settings.handlers.size, 0);
});

function tiled(x, y, width, height, extra = {}) {
    const rect = {x, y, width, height};
    return Object.assign(new Signals(), {
        rect,
        showing_on_its_workspace: () => true,
        get_window_type: () => 0,
        get_monitor: () => rect.x + rect.width / 2 < 0 ? 0 : 1,
        has_focus: () => false,
        is_maximized: () => false,
        get_frame_rect: () => rect,
        ...extra,
    });
}

test('tiled windows that cover an output together count as maximized', () => {
    const s = setup();
    const left = tiled(0, 32, 960, 1048);
    const right = tiled(960, 32, 960, 1048);
    s.windows.push(left);
    assert.deepEqual(s.flush(), ['W -1920 0 0', 'W 0 0 1']);
    s.windows.push(right);
    s.global.window_manager.emit('map');
    assert.deepEqual(s.flush(), ['W 0 0 5']);

    // Moving or resizing without any other event uncovers the wallpaper.
    right.rect.x = 980;
    right.emit('position-changed');
    assert.deepEqual(s.flush(), ['W 0 0 1']);
    left.rect.width = 980;
    left.emit('size-changed');
    assert.deepEqual(s.flush(), ['W 0 0 5']);
    left.rect.height = 1000;
    left.emit('size-changed');
    assert.deepEqual(s.flush(), ['W 0 0 1']);
    s.monitor.disable();
    assert.equal(left.handlers.size, 0);
});

test('opening the overview keeps the maximized state of covered outputs', () => {
    const s = setup();
    s.settings['overview-pause'] = true;
    s.windows.push(tiled(0, 32, 960, 1048), tiled(960, 32, 960, 1048));
    assert.deepEqual(s.flush(), ['W -1920 0 0', 'W 0 0 5']);
    s.Main.overview.visible = true;
    s.Main.overview.emit('showing');
    assert.deepEqual(s.flush(), ['W -1920 0 9', 'W 0 0 13']);
    s.Main.overview.visible = false;
    s.Main.overview.emit('hidden');
    assert.deepEqual(s.flush(), ['W -1920 0 0', 'W 0 0 5']);
    s.monitor.disable();
});

test('coverage handles rounding gaps, quarters, overlaps and other outputs', () => {
    const cases = [
        [[[0, 32, 959, 1048], [960, 32, 960, 1048]], 5],
        [[[0, 32, 950, 1048], [960, 32, 960, 1048]], 1],
        [[[0, 32, 960, 524], [960, 32, 960, 524], [0, 556, 960, 524], [960, 556, 960, 524]], 5],
        [[[0, 32, 960, 524], [960, 32, 960, 524], [0, 556, 960, 524]], 1],
        [[[0, 32, 1200, 1048], [700, 0, 1220, 1080]], 5],
        [[[100, 100, 1720, 900], [0, 32, 1900, 1048]], 1],
        // Spans from the left output; the right half of this one is covered.
        [[[-400, 32, 1360, 1048], [960, 32, 960, 1048]], 5],
    ];
    for (const [rects, flags] of cases) {
        const s = setup();
        s.windows.push(...rects.map(rect => tiled(...rect)));
        const lines = s.flush();
        assert.equal(lines.at(-1), `W 0 0 ${flags}`, JSON.stringify(rects));
        assert.match(lines[0], /^W -1920 0 [01]$/);
        s.monitor.disable();
    }
});

test('minimized and excluded windows do not cover an output', () => {
    const s = setup();
    let visible = true;
    s.windows.push(
        tiled(0, 32, 960, 1048, {showing_on_its_workspace: () => visible}),
        tiled(960, 32, 960, 1048, {get_wm_class: () => 'ignored'}));
    assert.equal(s.flush().at(-1), 'W 0 0 5');
    visible = false;
    s.global.window_manager.emit('minimize');
    assert.deepEqual(s.flush(), ['W 0 0 1']);
    visible = true;
    s.monitor.applyConfig(s.geometries[1], {generation: 3, applicationIds: ['ignored'], titles: []});
    assert.equal(s.flush().at(-1), 'W 0 0 1 3');
    s.monitor.disable();
});
