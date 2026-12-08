// Reports per-monitor covering-window state to the daemon for autopause.
// The renderer windows are hidden and can't observe other windows, so
// the extension computes the WAYWALLEN_WIN_HAS_* bitmask per monitor and
// pipes it to the renderer over stdin (it routes by monitor geometry and
// calls set_window_state). The daemon owns all pause policy.

import Meta from 'gi://Meta';
import GLib from 'gi://GLib';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';

import * as Wallpaper from './wallpaper.js';
import {WindowExclusions} from './windowExclusions.js';

const APPLICATION_ID = Wallpaper.APPLICATION_ID;

// Mirrors WAYWALLEN_WIN_HAS_* in waywallen_display.h.
const WIN_NON_MINIMIZED = 1 << 0;
const WIN_ACTIVE        = 1 << 1;
const WIN_MAXIMIZED     = 1 << 2;
const WIN_FULLSCREEN    = 1 << 3;

const DEBOUNCE_MS = 80;

// Grow each window by this much so rounding between tiled windows under
// fractional scaling does not count as a visible gap.
const COVER_TOLERANCE = 1;

// Whether the union of `rects` leaves no part of `area` visible.
function isCovered(area, rects) {
    let visible = [{x1: area.x, y1: area.y, x2: area.x + area.width, y2: area.y + area.height}];
    for (const rect of rects) {
        const x1 = rect.x - COVER_TOLERANCE;
        const y1 = rect.y - COVER_TOLERANCE;
        const x2 = rect.x + rect.width + COVER_TOLERANCE;
        const y2 = rect.y + rect.height + COVER_TOLERANCE;
        visible = visible.flatMap(v => {
            if (x1 >= v.x2 || x2 <= v.x1 || y1 >= v.y2 || y2 <= v.y1)
                return [v];
            const top = Math.max(y1, v.y1);
            const bottom = Math.min(y2, v.y2);
            return [
                {...v, y2: top},
                {...v, y1: bottom},
                {x1: v.x1, y1: top, x2: x1, y2: bottom},
                {x1: x2, y1: top, x2: v.x2, y2: bottom},
            ].filter(r => r.x1 < r.x2 && r.y1 < r.y2);
        });
        if (visible.length === 0)
            return true;
    }
    return false;
}

export class WindowStateMonitor {
    constructor(settings) {
        this._settings = settings;
        this._launcher = null;
        this._sigs = [];   // [obj, handlerId]
        this._lastFlags = new Map();  // monitor index -> last sent flags
        this._debounceId = 0;
        this._initId = 0;
        this._configs = new Map();
        this._windowSignals = new Map();
    }

    setLauncher(launcher) {
        this._launcher = launcher;
        // New renderer: force a resend of every monitor's state once its
        // display connection is up (set_window_state is dropped pre-connect).
        this._lastFlags.clear();
        this._configs.clear();
        if (this._initId)
            GLib.source_remove(this._initId);
        this._initId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 1500, () => {
            this._initId = 0;
            this._recompute();
            return GLib.SOURCE_REMOVE;
        });
    }

    enable() {
        const queue = () => this._queue();
        const wm = global.window_manager;
        const disp = global.display;
        const wsm = global.workspace_manager;
        const overview = Main.overview;
        this._sigs.push([wm, wm.connect('size-change', queue)]);    // (un)maximize / fullscreen
        this._sigs.push([wm, wm.connect('minimize', queue)]);
        this._sigs.push([wm, wm.connect('unminimize', queue)]);
        this._sigs.push([wm, wm.connect_after('map', queue)]);
        this._sigs.push([wm, wm.connect('destroy', queue)]);
        this._sigs.push([disp, disp.connect('notify::focus-window', queue)]);
        this._sigs.push([disp, disp.connect('window-entered-monitor', queue)]);
        this._sigs.push([disp, disp.connect('window-left-monitor', queue)]);
        this._sigs.push([disp, disp.connect('workareas-changed', queue)]);
        this._sigs.push([Main.layoutManager, Main.layoutManager.connect('monitors-changed', () => {
            this._lastFlags.clear();
            this._queue();
        })]);
        this._sigs.push([wsm, wsm.connect('active-workspace-changed', queue)]);
        this._sigs.push([wsm, wsm.connect('showing-desktop-changed', queue)]);
        this._sigs.push([this._settings, this._settings.connect('changed::overview-autopause', queue)]);
        this._sigs.push([this._settings, this._settings.connect('changed::overview-pause', queue)]);
        // Not debounced: pause before the opening animation competes for the GPU.
        this._sigs.push([overview, overview.connect('showing', () => this._recompute())]);
        this._sigs.push([overview, overview.connect('hidden', queue)]);
        this._queue();
    }

    disable() {
        for (const [window, signals] of this._windowSignals) {
            for (const id of signals) { try { window.disconnect(id); } catch (_e) {} }
        }
        this._windowSignals.clear();
        this._configs.clear();
        for (const [obj, id] of this._sigs) {
            try { obj.disconnect(id); } catch (_e) {}
        }
        this._sigs = [];
        if (this._debounceId) {
            GLib.source_remove(this._debounceId);
            this._debounceId = 0;
        }
        if (this._initId) {
            GLib.source_remove(this._initId);
            this._initId = 0;
        }
        this._launcher = null;
        this._lastFlags.clear();
    }

    _queue() {
        if (this._debounceId)
            return;
        this._debounceId = GLib.timeout_add(GLib.PRIORITY_DEFAULT,
            DEBOUNCE_MS, () => {
                this._debounceId = 0;
                this._recompute();
                return GLib.SOURCE_REMOVE;
            });
    }

    applyConfig(geometry, config) {
        this._configs.set(`${geometry.x},${geometry.y}`, new WindowExclusions(config));
        this._lastFlags.clear();
        this._recompute();
    }

    resetConfig(geometry) {
        this._configs.delete(`${geometry.x},${geometry.y}`);
        this._lastFlags.clear();
    }

    _recompute() {
        if (!this._launcher?.running)
            return;
        const ws = global.workspace_manager.get_active_workspace();
        if (!ws)
            return;

        const windows = ws.list_windows();
        for (const [window, signals] of this._windowSignals) {
            if (windows.includes(window)) continue;
            for (const id of signals) { try { window.disconnect(id); } catch (_e) {} }
            this._windowSignals.delete(window);
        }
        const acc = new Map();  // monitor index -> flags
        const rects = [];
        for (const w of windows) {
            if (!this._windowSignals.has(w)) {
                const signals = ['notify::title', 'notify::wm-class', 'notify::gtk-application-id',
                    'position-changed', 'size-changed']
                    .map(signal => w.connect(signal, () => this._queue()));
                this._windowSignals.set(w, signals);
            }
            // Show-desktop hides normal windows without minimizing them.
            if ((Main.overview.visible && !this._settings.get_boolean('overview-autopause')) ||
                w.skip_taskbar || !w.showing_on_its_workspace())
                continue;
            if (w.title?.includes(APPLICATION_ID))
                continue;
            if (w.get_window_type?.() !== Meta.WindowType.NORMAL)
                continue;
            const m = w.get_monitor();
            if (m < 0)
                continue;
            const geometry = global.display.get_monitor_geometry(m);
            const config = this._configs.get(`${geometry.x},${geometry.y}`);
            const applicationId = w.get_gtk_application_id?.() || w.get_wm_class?.() || '';
            const title = w.get_title?.() || '';
            if (config?.matches(applicationId, title)) continue;
            rects.push(w.get_frame_rect());
            let fl = (acc.get(m) ?? 0) | WIN_NON_MINIMIZED;
            if (w.has_focus())
                fl |= WIN_ACTIVE;
            if (w.fullscreen)
                fl |= WIN_FULLSCREEN;
            else if (this._isMaximized(w))
                fl |= WIN_MAXIMIZED;
            acc.set(m, fl);
        }

        // The overview covers every monitor; report it like a fullscreen window
        // so the daemon's fullscreen rule decides what to do.
        const overviewFlags =
            Main.overview.visible && this._settings.get_boolean('overview-pause')
                ? WIN_NON_MINIMIZED | WIN_FULLSCREEN : 0;

        const n = global.display.get_n_monitors();
        for (let m = 0; m < n; m++) {
            let fl = acc.get(m) ?? 0;
            // Windows that hide the wallpaper together, such as two tiled
            // halves, count as a maximized one.
            if (!(fl & (WIN_MAXIMIZED | WIN_FULLSCREEN)) &&
                isCovered(ws.get_work_area_for_monitor(m), rects))
                fl |= WIN_NON_MINIMIZED | WIN_MAXIMIZED;
            fl |= overviewFlags;
            if (this._lastFlags.get(m) === fl)
                continue;
            this._lastFlags.set(m, fl);
            const g = global.display.get_monitor_geometry(m);
            const config = this._configs.get(`${g.x},${g.y}`);
            const generation = config ? ` ${config.generation}` : '';
            this._launcher.writeStdin(`W ${g.x} ${g.y} ${fl}${generation}\n`);
        }
    }

    _isMaximized(w) {
        // is_maximized() is 49+; older versions use the maximized-* properties.
        if (typeof w.is_maximized === 'function')
            return w.is_maximized();
        return w.maximized_horizontally && w.maximized_vertically;
    }
}
