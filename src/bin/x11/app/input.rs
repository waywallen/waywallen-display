//! Pointer input on the desktop windows, forwarded to the daemon in the
//! same units the layer-shell client uses.
//!
//! Core events reach our windows only where nothing covers them. A file
//! manager's icon window covers the whole monitor and takes every click,
//! even where it is transparent (nemo-desktop), so pointer motion over it
//! is followed through XI2 raw motion on the root window plus QueryPointer
//! and forwarded as hover. Buttons come from XI2 raw button events the same
//! way. The icon window gets the click as well; it is forwarded only where
//! the icon window is fully transparent around the pointer, i.e. over empty
//! desktop and not over an icon or its label. Opaque icon windows (no alpha
//! channel) keep their clicks.

use super::{x11::Monitor, App};
use std::collections::HashMap;
use std::time::{Duration, Instant};
use waywallen_display as sys;
use x11rb::connection::{Connection as _, RequestConnection as _};
use x11rb::protocol::xinput::{self, ConnectionExt as _};
use x11rb::protocol::xproto::{
    ButtonPressEvent, ConnectionExt as _, ImageFormat, ImageOrder, MotionNotifyEvent, Window,
};
use x11rb::xcb_ffi::XCBConnection;

/// Hover updates over icon windows are coalesced to this interval; raw
/// motion arrives at the mouse's report rate.
pub const POINTER_INTERVAL_MS: i32 = 8;

/// `XIAllMasterDevices`.
const ALL_MASTER_DEVICES: u16 = 1;

/// Half the side of the square sampled around the pointer before a click
/// counts as landing on empty desktop; covers the gaps between the glyphs
/// of an icon label and between an icon and its label.
const PROBE_RADIUS: i16 = 4;

#[derive(Default)]
pub struct PointerForwarding {
    /// Raw motion arrived since the last QueryPointer.
    pub moved: bool,
    last_query: Option<Instant>,
    last_sent: Option<(Window, i16, i16)>,
    /// Core pointer button map; raw events carry physical buttons.
    button_map: Vec<u8>,
    /// Buttons pressed on empty desktop, with the window that got the press.
    held: HashMap<u8, Window>,
}

/// Asks for XI2 raw pointer events on the root window. Without XInput 2
/// hover over icon windows is simply not forwarded, and without 2.1 clicks
/// are not either: 2.0 clients get no raw events while the icon window
/// holds the implicit grab of a press, so the release would be lost.
pub fn select_raw_events(conn: &XCBConnection, root: Window) {
    let selected = (|| -> anyhow::Result<()> {
        conn.extension_information(xinput::X11_EXTENSION_NAME)?
            .ok_or_else(|| anyhow::anyhow!("no XInputExtension"))?;
        let version = conn.xinput_xi_query_version(2, 1)?.reply()?;
        let version = (version.major_version, version.minor_version);
        if version.0 < 2 {
            anyhow::bail!("XInput {}.{}", version.0, version.1);
        }
        let mut mask = xinput::XIEventMask::RAW_MOTION;
        if version >= (2, 1) {
            mask |= xinput::XIEventMask::RAW_BUTTON_PRESS | xinput::XIEventMask::RAW_BUTTON_RELEASE;
        } else {
            log::warn!("XInput 2.0, no clicks under icon windows");
        }
        conn.xinput_xi_select_events(
            root,
            &[xinput::EventMask {
                deviceid: ALL_MASTER_DEVICES,
                mask: vec![mask],
            }],
        )?;
        Ok(())
    })();
    if let Err(error) = selected {
        log::warn!("XI2 raw events unavailable, no input under icon windows: {error:#}");
    }
}

impl PointerForwarding {
    /// Re-reads the core pointer button map; an identity map on failure.
    pub fn read_button_map(&mut self, conn: &XCBConnection) {
        self.button_map = conn
            .get_pointer_mapping()
            .ok()
            .and_then(|cookie| cookie.reply().ok())
            .map(|reply| reply.map)
            .unwrap_or_default();
    }
}

/// The core button a physical button is mapped to; 0 is disabled.
pub fn logical_button(map: &[u8], physical: u32) -> Option<u8> {
    let physical = u8::try_from(physical).ok().filter(|button| *button > 0)?;
    let logical = map
        .get(usize::from(physical) - 1)
        .copied()
        .unwrap_or(physical);
    (logical > 0).then_some(logical)
}

/// The square of `PROBE_RADIUS` around `(x, y)`, clipped to a window of
/// `width` x `height`, as `(x, y, width, height)`.
pub fn probe_rect(x: i16, y: i16, width: u16, height: u16) -> Option<(i16, i16, u16, u16)> {
    let clip = |center: i16, size: u16| {
        let start = (i32::from(center) - i32::from(PROBE_RADIUS)).max(0);
        let end = (i32::from(center) + i32::from(PROBE_RADIUS) + 1).min(i32::from(size));
        (start < end).then(|| (start as i16, (end - start) as u16))
    };
    let (x, width) = clip(x, width)?;
    let (y, height) = clip(y, height)?;
    Some((x, y, width, height))
}

/// Whether every pixel of a 32 bits per pixel Z-format image has zero
/// alpha. `alpha_mask` holds the pixel bits outside the visual's colour
/// masks; it is 0 for visuals without alpha.
pub fn fully_transparent(data: &[u8], msb_first: bool, alpha_mask: u32) -> bool {
    alpha_mask != 0
        && !data.is_empty()
        && data.chunks_exact(4).all(|pixel| {
            let bytes = [pixel[0], pixel[1], pixel[2], pixel[3]];
            let value = if msb_first {
                u32::from_be_bytes(bytes)
            } else {
                u32::from_le_bytes(bytes)
            };
            value & alpha_mask == 0
        })
}

/// The monitor-local position of a root point, if it is on `monitor`.
pub fn monitor_local(monitor: &Monitor, root_x: i16, root_y: i16) -> Option<(i16, i16)> {
    let x = i32::from(root_x) - i32::from(monitor.x);
    let y = i32::from(root_y) - i32::from(monitor.y);
    ((0..i32::from(monitor.width)).contains(&x) && (0..i32::from(monitor.height)).contains(&y))
        .then_some((x as i16, y as i16))
}

/// linux/input-event-codes.h
const BTN_LEFT: u32 = 0x110;
const BTN_RIGHT: u32 = 0x111;
const BTN_MIDDLE: u32 = 0x112;
const BTN_SIDE: u32 = 0x113;
const BTN_EXTRA: u32 = 0x114;

/// One wheel notch. libinput reports a notch as 15 on wl_pointer.axis and
/// the layer-shell client divides that by 10.
const WHEEL_NOTCH: f32 = 1.5;

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum PointerAction {
    Button(u32),
    Scroll { dx: f32, dy: f32 },
}

/// Maps a core X11 button number to an evdev button code or a wheel step.
pub fn map_button(detail: u8) -> Option<PointerAction> {
    Some(match detail {
        1 => PointerAction::Button(BTN_LEFT),
        2 => PointerAction::Button(BTN_MIDDLE),
        3 => PointerAction::Button(BTN_RIGHT),
        4 => PointerAction::Scroll {
            dx: 0.0,
            dy: -WHEEL_NOTCH,
        },
        5 => PointerAction::Scroll {
            dx: 0.0,
            dy: WHEEL_NOTCH,
        },
        6 => PointerAction::Scroll {
            dx: -WHEEL_NOTCH,
            dy: 0.0,
        },
        7 => PointerAction::Scroll {
            dx: WHEEL_NOTCH,
            dy: 0.0,
        },
        8 => PointerAction::Button(BTN_SIDE),
        9 => PointerAction::Button(BTN_EXTRA),
        _ => return None,
    })
}

impl App {
    /// Forwards the pointer position as motion when it hovers an icon
    /// window; over our own windows core MotionNotify already does that.
    pub(super) fn forward_pointer_over_icons(&mut self) {
        if !self.pointer.moved || self.stacking.icon_toplevels.is_empty() {
            self.pointer.moved = false;
            return;
        }
        let interval = Duration::from_millis(POINTER_INTERVAL_MS as u64);
        if self
            .pointer
            .last_query
            .is_some_and(|last| last.elapsed() < interval)
        {
            return;
        }
        self.pointer.moved = false;
        self.pointer.last_query = Some(Instant::now());
        let Some(reply) = self
            .conn
            .query_pointer(self.screen.root)
            .ok()
            .and_then(|cookie| cookie.reply().ok())
        else {
            return;
        };
        if !reply.same_screen || !self.stacking.icon_toplevels.contains_key(&reply.child) {
            return;
        }
        let target = self.outputs.iter().find_map(|(window, entry)| {
            monitor_local(&entry.monitor, reply.root_x, reply.root_y).map(|(x, y)| (*window, x, y))
        });
        let Some((window, x, y)) = target else {
            return;
        };
        if self.pointer.last_sent == Some((window, x, y)) {
            return;
        }
        let Some((name, display)) = self.ready_display(window) else {
            return;
        };
        let rc = unsafe {
            sys::waywallen_display_send_pointer_motion(display, f32::from(x), f32::from(y), 0, 0)
        };
        if rc < 0 {
            log::debug!("[{name}] send pointer_motion (under icons) failed: {rc}");
        } else {
            log::trace!("[{name}] pointer over icon window at ({x}, {y})");
            self.pointer.last_sent = Some((window, x, y));
        }
    }

    fn ready_display(&self, window: u32) -> Option<(&str, *mut sys::waywallen_display_t)> {
        let entry = self.outputs.get(&window)?;
        let binding = entry.binding.as_ref()?;
        let session = entry
            .session
            .as_ref()
            .filter(|session| session.is_ready())?;
        Some((binding.display_name.as_str(), session.display.0))
    }

    pub(super) fn handle_motion(&self, event: &MotionNotifyEvent) {
        let Some((name, display)) = self.ready_display(event.event) else {
            return;
        };
        // Core event times wrap at 32 bits; let the display library stamp
        // CLOCK_MONOTONIC instead, as layer-shell does.
        let rc = unsafe {
            sys::waywallen_display_send_pointer_motion(
                display,
                f32::from(event.event_x),
                f32::from(event.event_y),
                0,
                0,
            )
        };
        if rc < 0 {
            log::debug!("[{name}] send pointer_motion failed: {rc}");
        }
    }

    pub(super) fn handle_button(&self, event: &ButtonPressEvent, pressed: bool) {
        self.send_button(
            event.event,
            f32::from(event.event_x),
            f32::from(event.event_y),
            event.detail,
            pressed,
        );
    }

    /// Forwards a raw button event when the pointer is over empty desktop
    /// under an icon window. A release follows its forwarded press.
    pub(super) fn handle_raw_button(&mut self, physical: u32, pressed: bool) {
        let Some(button) = logical_button(&self.pointer.button_map, physical) else {
            return;
        };
        if !pressed && !self.pointer.held.contains_key(&button) {
            return;
        }
        let Some(reply) = self
            .conn
            .query_pointer(self.screen.root)
            .ok()
            .and_then(|cookie| cookie.reply().ok())
        else {
            return;
        };
        if !pressed {
            let Some(window) = self.pointer.held.remove(&button) else {
                return;
            };
            let Some(entry) = self.outputs.get(&window) else {
                return;
            };
            let x = i32::from(reply.root_x) - i32::from(entry.monitor.x);
            let y = i32::from(reply.root_y) - i32::from(entry.monitor.y);
            self.send_button(window, x as f32, y as f32, button, false);
            return;
        }
        if !reply.same_screen {
            return;
        }
        let Some(&icons) = self.stacking.icon_toplevels.get(&reply.child) else {
            return;
        };
        let target = self.outputs.iter().find_map(|(window, entry)| {
            monitor_local(&entry.monitor, reply.root_x, reply.root_y).map(|(x, y)| (*window, x, y))
        });
        let Some((window, x, y)) = target else {
            return;
        };
        if !self.transparent_at(icons, reply.root_x, reply.root_y) {
            return;
        }
        if self.send_button(window, f32::from(x), f32::from(y), button, true)
            && matches!(map_button(button), Some(PointerAction::Button(_)))
        {
            self.pointer.held.insert(button, window);
        }
    }

    /// Whether `window` has an alpha channel and is fully transparent
    /// around the root point.
    fn transparent_at(&self, window: Window, root_x: i16, root_y: i16) -> bool {
        let conn = &self.conn;
        let (Ok(geometry), Ok(local)) = (
            conn.get_geometry(window),
            conn.translate_coordinates(self.screen.root, window, root_x, root_y),
        ) else {
            return false;
        };
        let (Ok(geometry), Ok(local)) = (geometry.reply(), local.reply()) else {
            return false;
        };
        if geometry.depth != 32 {
            return false;
        }
        let Some((x, y, width, height)) =
            probe_rect(local.dst_x, local.dst_y, geometry.width, geometry.height)
        else {
            return false;
        };
        let Some(image) = conn
            .get_image(ImageFormat::Z_PIXMAP, window, x, y, width, height, !0)
            .ok()
            .and_then(|cookie| cookie.reply().ok())
        else {
            return false;
        };
        let setup = conn.setup();
        let alpha_mask = setup
            .roots
            .iter()
            .flat_map(|screen| &screen.allowed_depths)
            .filter(|depth| depth.depth == 32)
            .flat_map(|depth| &depth.visuals)
            .find(|visual| visual.visual_id == image.visual)
            .map(|visual| !(visual.red_mask | visual.green_mask | visual.blue_mask))
            .unwrap_or(0);
        fully_transparent(
            &image.data,
            setup.image_byte_order == ImageOrder::MSB_FIRST,
            alpha_mask,
        )
    }

    fn send_button(&self, window: Window, x: f32, y: f32, detail: u8, pressed: bool) -> bool {
        let Some((name, display)) = self.ready_display(window) else {
            return false;
        };
        let rc = match map_button(detail) {
            Some(PointerAction::Button(button)) => {
                let state = if pressed {
                    sys::WAYWALLEN_POINTER_BUTTON_STATE_PRESSED
                } else {
                    sys::WAYWALLEN_POINTER_BUTTON_STATE_RELEASED
                };
                unsafe {
                    sys::waywallen_display_send_pointer_button(display, x, y, button, state, 0, 0)
                }
            }
            // The server reports every wheel step as a press/release pair.
            Some(PointerAction::Scroll { dx, dy }) if pressed => unsafe {
                sys::waywallen_display_send_pointer_axis(
                    display,
                    x,
                    y,
                    dx,
                    dy,
                    sys::WAYWALLEN_POINTER_AXIS_SOURCE_WHEEL,
                    0,
                    0,
                )
            },
            _ => return false,
        };
        if rc < 0 {
            log::debug!("[{name}] send pointer input failed: {rc}");
            return false;
        }
        log::trace!(
            "[{name}] pointer button {detail} {} at ({x}, {y})",
            if pressed { "pressed" } else { "released" }
        );
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn root_points_map_to_the_monitor_under_them() {
        let right = Monitor {
            name: "HDMI-A-0".into(),
            x: 1920,
            y: 0,
            width: 1280,
            height: 1024,
            refresh_mhz: 60_000,
            identity: String::new(),
        };
        assert_eq!(monitor_local(&right, 1920, 0), Some((0, 0)));
        assert_eq!(monitor_local(&right, 3199, 1023), Some((1279, 1023)));
        assert_eq!(monitor_local(&right, 1919, 10), None);
        assert_eq!(monitor_local(&right, 3200, 10), None);
        assert_eq!(monitor_local(&right, 2000, 1024), None);
    }

    #[test]
    fn raw_buttons_follow_the_pointer_map() {
        let left_handed = [3, 2, 1, 4, 5];
        assert_eq!(logical_button(&left_handed, 1), Some(3));
        assert_eq!(logical_button(&left_handed, 3), Some(1));
        assert_eq!(logical_button(&left_handed, 9), Some(9));
        assert_eq!(logical_button(&[0, 2, 3], 1), None);
        assert_eq!(logical_button(&[], 2), Some(2));
        assert_eq!(logical_button(&[], 0), None);
        assert_eq!(logical_button(&[], 256), None);
    }

    #[test]
    fn probe_is_clipped_to_the_window() {
        assert_eq!(probe_rect(100, 100, 1920, 1080), Some((96, 96, 9, 9)));
        assert_eq!(probe_rect(0, 1079, 1920, 1080), Some((0, 1075, 5, 5)));
        assert_eq!(probe_rect(-10, 5, 1920, 1080), None);
        assert_eq!(probe_rect(5, 1090, 1920, 1080), None);
    }

    #[test]
    fn only_zero_alpha_counts_as_empty_desktop() {
        const ARGB: u32 = 0xff00_0000;
        let clear = [0u8; 16];
        // A dark label shadow, little-endian ARGB 0x17000000.
        let mut shadow = clear;
        shadow[7] = 0x17;
        assert!(fully_transparent(&clear, false, ARGB));
        assert!(!fully_transparent(&shadow, false, ARGB));
        // The same pixel bytes read big-endian put 0x17 in the blue bits.
        assert!(fully_transparent(&[0, 0, 0, 0, 0, 0, 0, 0x17], true, ARGB));
        assert!(!fully_transparent(&[0x17, 0, 0, 0], true, ARGB));
        // No alpha channel, no transparency.
        assert!(!fully_transparent(&clear, false, 0));
        assert!(!fully_transparent(&[], false, ARGB));
    }

    #[test]
    fn core_buttons_map_to_evdev_codes_and_wheel_steps() {
        assert_eq!(map_button(1), Some(PointerAction::Button(BTN_LEFT)));
        assert_eq!(map_button(2), Some(PointerAction::Button(BTN_MIDDLE)));
        assert_eq!(map_button(3), Some(PointerAction::Button(BTN_RIGHT)));
        assert_eq!(
            map_button(5),
            Some(PointerAction::Scroll {
                dx: 0.0,
                dy: WHEEL_NOTCH
            })
        );
        assert_eq!(map_button(9), Some(PointerAction::Button(BTN_EXTRA)));
        assert_eq!(map_button(12), None);
    }
}
