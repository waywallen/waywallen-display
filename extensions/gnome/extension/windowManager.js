// Keeps the renderer's MetaWindow minimized / at-bottom / positioned so it
// never paints on top while its wl_surface keeps committing for the
// Clutter.Clone. Driven by JSON state in the window title:
//   @<APP_ID>!<json>|<monitor_index>

import Clutter from 'gi://Clutter';
import GLib from 'gi://GLib';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';

import * as Wallpaper from './wallpaper.js';

const APPLICATION_ID = Wallpaper.APPLICATION_ID;
const TITLE_PREFIX = `@${APPLICATION_ID}!`;

class ManagedWindow {
    constructor(window, launcher, actor = null, onUnmanaged = null) {
        this._window = window;
        this._launcher = launcher;
        this._actor = null;
        this._actorLastChildId = 0;
        this._actorDestroyId = 0;
        this._scanoutBlocker = null;
        this._signals = [];
        this._lowerIdleId = 0;
        this._states = {
            keepAtBottom: false,
            keepMinimized: false,
            keepPosition: false,
            position: [0, 0],
        };

        this.attachActor(actor ?? window.get_compositor_private?.() ?? null);

        this._signals.push(window.connect('notify::title',
            () => this._parseTitle()));

        // Any raise (focus, alt-tab, etc.) → lower immediately.
        this._signals.push(window.connect_after('raised', () => {
            if (this._states.keepAtBottom)
                this._window.lower();
        }));

        // Some shells try to promote our window to "above"; revert.
        this._signals.push(window.connect('notify::above', () => {
            if (this._states.keepAtBottom && this._window.above)
                this._window.unmake_above();
        }));

        // If anything unminimizes us, snap back immediately.
        this._signals.push(window.connect('notify::minimized', () => {
            if (this._states.keepMinimized && !this._window.minimized)
                this._minimize();
        }));

        this._signals.push(window.connect('position-changed', () => {
            if (this._states.keepPosition) {
                const [x, y] = this._states.position;
                this._window.move_frame(true, x, y);
            }
        }));

        if (onUnmanaged) {
            this._signals.push(window.connect('unmanaged', () => {
                onUnmanaged();
            }));
        }

        this._parseTitle();
    }

    setLauncher(launcher) {
        this._launcher = launcher;
    }

    attachActor(actor) {
        if (!actor || this._actor === actor)
            return;
        this._detachActor();
        if (typeof Clutter.Actor !== 'function' ||
            typeof actor.add_child !== 'function')
            return;

        // Mutter promotes an unobscured monitor-sized top MetaWindowActorWayland
        // to KMS direct scanout when its last child is surface_container, which
        // bypasses Clutter stage composition and hides GNOME Shell's uiGroup
        // (top panel / dock) on an empty desktop if the actor is ever mapped.
        // Keeping a zero-sized hidden child last disables direct scanout for
        // this source actor without affecting Clutter.Clone rendering.
        const blocker = new Clutter.Actor({
            name: 'waywallen-scanout-blocker',
            width: 0,
            height: 0,
            opacity: 0,
            reactive: false,
            visible: false,
        });
        this._actor = actor;
        this._scanoutBlocker = blocker;
        actor.add_child(blocker);
        if (typeof actor.set_child_above_sibling === 'function' &&
            actor.get_last_child?.() !== blocker)
            actor.set_child_above_sibling(blocker, null);

        if (typeof actor.connect === 'function') {
            this._actorLastChildId = actor.connect('notify::last-child', () => {
                if (!this._actor || !this._scanoutBlocker)
                    return;
                if (this._scanoutBlocker.get_parent?.() === this._actor &&
                    this._actor.get_last_child?.() !== this._scanoutBlocker)
                    this._actor.set_child_above_sibling?.(this._scanoutBlocker, null);
            });
            this._actorDestroyId = actor.connect('destroy', () => {
                this._actor = null;
                this._actorLastChildId = 0;
                this._actorDestroyId = 0;
                this._scanoutBlocker = null;
            });
        }
    }

    _detachActor() {
        const actor = this._actor;
        const lastChildId = this._actorLastChildId;
        const destroyId = this._actorDestroyId;
        const blocker = this._scanoutBlocker;
        this._actor = null;
        this._actorLastChildId = 0;
        this._actorDestroyId = 0;
        this._scanoutBlocker = null;

        if (actor && lastChildId) {
            try { actor.disconnect(lastChildId); } catch (_e) {}
        }
        if (actor && destroyId) {
            try { actor.disconnect(destroyId); } catch (_e) {}
        }
        if (blocker) {
            try { blocker.destroy(); } catch (_e) {}
        }
    }

    _parseTitle() {
        const title = this._window?.title;
        if (!title || !title.startsWith(TITLE_PREFIX))
            return;
        // Title: @<APP_ID>!<json>|<idx>
        const after = title.slice(TITLE_PREFIX.length);
        const pipe = after.indexOf('|');
        const jsonStr = pipe >= 0 ? after.slice(0, pipe) : after;
        try {
            const parsed = JSON.parse(jsonStr);
            this._states = {...this._states, ...parsed};
        } catch (_e) {
            // Malformed title from the renderer; keep previous state.
        }
        this._refresh();
    }

    _refresh() {
        if (!this._window)
            return;
        if (this._states.keepAtBottom && this._window.above)
            this._window.unmake_above();
        if (this._states.keepMinimized && !this._window.minimized) {
            this._minimize();
        } else if (this._states.keepAtBottom && !this._window.minimized &&
                   !this._lowerIdleId) {
            // Defer to idle: lower() before mutter assigns a stack position
            // trips a set_stack_position_no_sync CRITICAL.
            this._lowerIdleId = GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
                this._lowerIdleId = 0;
                try { this._window?.lower(); } catch (_e) {}
                return GLib.SOURCE_REMOVE;
            });
        }
        if (this._states.keepPosition) {
            const [x, y] = this._states.position;
            this._window.move_frame(true, x, y);
        }
    }

    _minimize() {
        const actor = this._actor ?? this._window.get_compositor_private?.();
        if (actor) {
            actor.remove_all_transitions?.();
            Main.wm?.skipNextEffect?.(actor);
        }
        // Mutter cannot minimize skip-taskbar windows. Clear the exclusion
        // temporarily and restore it before the queued visibility update.
        const wasSkipped = this._window.skip_taskbar;
        if (wasSkipped)
            this._launcher?.setWindowListVisible(this._window, true);
        try {
            this._window.minimize();
        } finally {
            if (wasSkipped)
                this._launcher?.setWindowListVisible(this._window, false);
        }
    }

    disconnect() {
        if (this._lowerIdleId) {
            GLib.source_remove(this._lowerIdleId);
            this._lowerIdleId = 0;
        }
        this._detachActor();
        if (!this._window)
            return;
        for (const id of this._signals) {
            try { this._window.disconnect(id); } catch (_e) {}
        }
        this._signals = [];
        this._window = null;
        this._launcher = null;
    }
}

export class WindowManager {
    constructor() {
        this._managed = new Map();   // MetaWindow -> ManagedWindow
        this._createdId = 0;
        this._mapId = 0;
        // Used to verify window ownership via Meta.WaylandClient.owns_window.
        this._launcher = null;
    }

    setLauncher(launcher) {
        this._launcher = launcher;
        for (const [win, mw] of this._managed.entries()) {
            mw.setLauncher(launcher);
            if (win.minimized)
                this._launcher?.setWindowListVisible(win, false);
        }
        this._scanExistingWindows();
    }

    enable() {
        if (global.display?.connect) {
            this._createdId = global.display.connect('window-created',
                (_display, win) => this._onWindowCreated(win));
        }
        this._mapId = global.window_manager.connect_after('map',
            (_wm, actor) => this._onMap(actor));
        this._scanExistingWindows();
    }

    _matches(win) {
        if (!win)
            return false;
        // Two acceptance gates, either suffices: title match (cheap)
        // or wayland-client ownership (authoritative).
        const titleOk = win.title?.startsWith(TITLE_PREFIX);
        const ownsOk = this._launcher?.ownsWindow?.(win);
        return Boolean(titleOk || ownsOk);
    }

    _onWindowCreated(win) {
        if (!this._matches(win))
            return;
        // Skip GNOME Shell's async map animation so completed_map finishes
        // synchronously before connect_after('map') minimizes the window.
        const actor = win.get_compositor_private?.();
        if (actor)
            Main.wm?.skipNextEffect?.(actor);
    }

    _scanExistingWindows() {
        const windows = global.display?.list_all_windows?.() ?? [];
        for (const win of windows) {
            if (!this._matches(win))
                continue;
            const actor = win.get_compositor_private?.();
            if (win.showing_on_its_workspace?.() || actor?.visible)
                this._manage(win, actor);
            else if (actor)
                Main.wm?.skipNextEffect?.(actor);
        }
    }

    _onMap(actor) {
        const win = actor?.get_meta_window?.();
        if (!this._matches(win))
            return;
        this._manage(win, actor);
    }

    _manage(win, actor = null) {
        const resolvedActor = actor ?? win.get_compositor_private?.() ?? null;
        const existing = this._managed.get(win);
        if (existing) {
            existing.setLauncher(this._launcher);
            existing.attachActor(resolvedActor);
            return;
        }
        const mw = new ManagedWindow(win, this._launcher, resolvedActor, () => {
            const entry = this._managed.get(win);
            if (entry) {
                entry.disconnect();
                this._managed.delete(win);
            }
        });
        // Minimize first: setting the native exclusion disables minimizing.
        this._launcher?.setWindowListVisible(win, false);
        this._managed.set(win, mw);
    }

    disable() {
        if (this._createdId) {
            global.display?.disconnect?.(this._createdId);
            this._createdId = 0;
        }
        if (this._mapId) {
            global.window_manager.disconnect(this._mapId);
            this._mapId = 0;
        }
        for (const mw of this._managed.values())
            mw.disconnect();
        this._managed.clear();
        this._launcher = null;
    }
}
