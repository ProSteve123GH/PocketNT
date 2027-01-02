# Windows 11 shell consistency

Living specification for PocketNT's Windows 11-style shell surfaces. Documents both the
**current implementation** (verified against `shell/`, `app/src/com/pocketnt/app/`,
`kernel/src/win32k/`) and **design intent**. Companion to `architecture.md`; constraints
are those in `AGENTS.md` (external resolution authoritative, main screen contains with
black bars, sidebar handle always reachable, idempotent upgrades, Wi-Fi/Bluetooth status +
toggles only).

Last verified against commit `873166e` ("Integrate QP-1, EX1 cursor, Transfer mode, and
icon clipping/DPI fix").

---

## 0. Scope and non-goals

### Scope

- PocketNT-owned shell surfaces drawn by `shell/*.cpp` using `ui::*` tokens
  (taskbar, Start menu, Quick Settings, switcher, tray, search, wallpaper/viewer).
- Theme propagation from Android to the Windows shell and guest-app registry.
- Taskbar alignment/customization and hotkeys.
- External display modes (Mirror/Extend/Transfer) and their resolution/input rules.
- Upgrade/idempotence across rootfs replacement.

### Non-goals

- No true DWM Mica/Acrylic blur (solid fills + simple alpha only — see Material fallback).
- No auto-hide taskbar, jump lists, widgets/news, per-monitor taskbars, notification center.
- No full Wi-Fi/Bluetooth pairing UI (status + toggle only, Settings fallback).
- No emulator-based validation; device testing on real hardware only.
- No restyling of guest application client areas.

---

## 1. Theme source of truth

### Theme source of truth

Android (and, on Android 12+, `UiModeManager`) is the source of truth for light/dark.
PocketNT never invents a theme; the shell is a *consumer*:

- `PanelActivity.attachBaseContext()` calls `Older.themed(base)`, which on pre-Android 12
  recreates a configuration context from the `theme` preference (`MODE_NIGHT_AUTO/NO/YES`);
  on Android 12+ `Older.theme()` calls `UiModeManager.setApplicationNightMode(...)`.
- `PanelActivity.theme(Configuration)` resolves the effective mode from
  `Configuration.UI_MODE_NIGHT_MASK` and calls `session.setTheme(theme)` ("light"/"dark").
- `Session.setTheme()` forwards it to the shell through `tellLook()` as part of the
  `edge … theme` launch line.
- `shell/main.cpp` (`edge … [dark|light]`) calls `ui::keep_theme(name)` once, then
  `taskbar::look_message()` propagates `PntLook` so a running taskbar reloads.

### Registry mapping (`shell/ui.cpp`)

`ui::keep_theme()` writes the Windows theme registry so *guest* surfaces (Explorer,
Task Manager) honour it:

| Registry | Value | Meaning |
| --- | --- | --- |
| `HKCU\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize` | `AppsUseLightTheme` (DWORD) | 1 = light apps |
| same | `SystemUsesLightTheme` (DWORD) | 1 = light system surfaces |
| `HKCU\Software\PocketNT\Shell` (`ui::kKey`) | `ThemeForPrograms` (SZ) | last theme told to programs; written only when it changes |
| same | `Theme` (SZ) | current shell theme name ("light"/"dark") |

`keep_theme` compares `ThemeForPrograms` to the requested name and only rewrites the
`Personalize` values (and broadcasts `WM_SETTINGCHANGE` / `ImmersiveColorSet`) when they
differ, avoiding spurious theme flips. `ui::load_theme()` reads `Theme` back into the
shell's colour tokens.

### Modes

The user-facing setting (`MainActivity`, `PREF_THEME`) offers three modes, mapped to
`UiModeManager` constants:

1. **Follow Android** (`MODE_NIGHT_AUTO`) — default.
2. **Light** (`MODE_NIGHT_NO`).
3. **Dark** (`MODE_NIGHT_YES`).

### PocketNT-owned palette

`ui::load_theme()` selects between two Fluent-ish neutral palettes (not Mica/Acrylic — see
§4). All shell surfaces use these tokens: `kBar`, `kPanel`, `kBorder`, `kHover`,
`kActive`, `kField`, `kText`, `kFaint`, `kAccent`, `kAlert`.

### Upgrade behaviour and idempotence

- The choice is stored in `SharedPreferences("app")` key `theme` (default
  `MODE_NIGHT_AUTO`), so it survives rootfs replacement and app updates.
- `Older.themed()` re-applies the stored mode on every `attachBaseContext`, including
  after an update over an old rootfs.
- If `pntshell.exe` is absent (rootfs built without the shell), `Session.shell()`
  returns `notepad.exe` and the desktop still launches.
- Theme is re-told to the shell on every `Session.tellLook()` once `shellThere`/`hasShell()`
  become true, so a shell that starts late picks up the current theme.

---

## 2. Taskbar customization

### Alignment modes

- **Left** (default) and **Center**, matching Windows 11.
- Persisted in the Windows registry, exactly where Explorer keeps it:
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced`, value `TaskbarAl`
  (DWORD, 0 = left, 1 = center). `taskbar::read_align()` reads it; `set_alignment()`
  writes it and broadcasts `PntTaskbarAlign` so any other `Shell_TrayWnd` instance
  re-reads.
- The app also keeps a boolean `taskbar_center` in `SharedPreferences("app")` and, on
  save, runs `pntshell.exe taskbar_align center|left`.

### Icon layout and centering logic (`shell/taskbar.cpp`, `rect_of()`)

- Base button width `px(46)`, icon `px(30)`, tray slot `px(30)`.
- Search box: `px(200)` on screens >= 1400 px, otherwise collapses to a `px(46)` icon.
- Left cluster = Start + Search + Tasks + Menu = `3*button + search`.
- Right cluster = tray icons + overflow arrow + Quick Settings `px(156)` + clock
  `px(96)` + Show Desktop `px(8)` + `px(4)` gap.
- Window buttons get `min(px(172), room / n)` each, room = bar minus both clusters.
- When centered (`g_middle`), the whole left cluster + window buttons are centered on
  the *full* bar (independent of side margins), clamped to `[g_edge, right - wide]`.
- `g_edge` (round-corner free space) is set by the Android side via `look_message()`
  (`PntLook`), default 0.

### Hotkeys (`kKeys[]`)

Registered with `RegisterHotKey` on the taskbar thread:

| Shortcut | Action |
| --- | --- |
| Alt+Tab / Alt+Shift+Tab | switcher step |
| Win+Tab | switcher toggle |
| Win+E | File Explorer |
| Win+R | Run dialog |
| Win+D / Win+M | Show desktop |
| Win+S | Start toggle |
| Win+N | notification list (tray overflow) |
| Win+Left/Right/Up/Down | snap active window |
| Ctrl+Shift+Esc | Task Manager |

### Quick Settings integration

The taskbar's right cluster contains a Quick Settings button (`Part::QuickSettings`)
showing Wi-Fi, Bluetooth and battery glyphs plus a battery percentage. Clicking it opens
the QP-1 panel (`shell/quicksettings.cpp`) — see §4. The panel's refresh runs every
second inside `look_again()`.

### Win11 parity gaps (not implemented)

- Auto-hide taskbar.
- Jump lists / per-app recent documents.
- Notification Center (only a tray overflow + unread dot on the clock).
- Widgets / News and Interests.
- Per-monitor taskbars (single bar on the primary/combined screen).
- True acrylic/mica backdrop (solid colour only — see §4).
- Touch keyboard / IME indicator integration beyond the tray.

---

## 3. External display modes

### Modes (`ExternalOutput.MODE_*`)

| Mode | Value | Semantics |
| --- | --- | --- |
| Off | 0 | No projection; desktop lives on the phone only. |
| Mirror | 1 | Desktop runs at the external display's resolution; phone shows the same frame contained (black bars allowed). |
| Extend | 2 | Combined desktop: phone region + external region side by side; external shows its crop. |
| Transfer | 3 | External runs a full desktop at external resolution; phone becomes a touchpad with the existing keyboard controls. |

Mode is stored in `SharedPreferences("app")` key `external_mode` (default `-1`, which
migrates to Mirror if auto-output is enabled else Off). Auto-output (`external_auto`) and
fill-screen (`external_fill`) are separate booleans.

### Resolution policy

- **External resolution is authoritative.** In Mirror/Transfer, `syncSize()` derives
  `targetWidth/Height` from the external raw size (optionally scaled by the user's
  resolution percent and shape), then calls `session.showDesktop(...)`. The phone does
  not dictate the desktop size.
- In Extend, `targetWidth/Height` = external raw size; the combined frame is
  `phone[0] + tvW` x `max(phone[1], tvH)` (see `MainActivity.onSize()`).
- The phone screen **contains** the desktop with black bars when resolutions differ; it
  never clips icons. This is enforced in `PanelView`/`PanelActivity` scaling and by
  `autoDpi()` using external `rawWidth` only in Extend mode (commit `873166e` fix for
  Tab A11+ icon clipping/Edge overlap).
- `autoDpi()` (`PanelActivity`): in Extend mode, 192 dpi for >=3200 px wide external,
  120 dpi for >=2400 px, else 96 dpi; otherwise `min(480, 24 * (4*scale + 0.25))`.

### Input mapping per mode

- **Mirror/Transfer:** phone touchpad drives the single cursor; external display window
  also accepts direct USB/Bluetooth mouse and keyboard (`ExternalDisplayView.onMouse`,
  `onCapturedPointerEvent`, keyboard capture on Android 13+).
- **Extend:** combined frame; tablet viewport is the left region, external is the right
  crop. `ExternalOutput.onFrame()` crops `Bitmap (originX …)` for the external view.
- **Transfer:** phone becomes touchpad; `onExternalOutputChanged` sets `touchpad = true`
  and `updateExternalUi(true, …)`; keyboard controls (soft keys, IME) remain available
  via the external bar.

### Mode transitions (`MainActivity` / `ExternalOutput`)

Transitions normalize touchpad state:

- Off -> bring desktop back to phone (`bringBack()`).
- Extend -> combined refresh (`syncSize()` + `onSize()`).
- Mirror/Transfer -> `syncSize()` + UI update; Mirror additionally
  `panel.setFillScreen(false)`.

### Known limitations

- Extend uses a **combined frame**, not true independent monitors (see §6). The phone
  and TV share one framebuffer split at `extendOriginX`.
- No true independent capture per monitor yet; windows are composed into one surface.
- External absolute input adds the viewport origin exactly once (EX1 contract); relative
  captured-pointer input is scaled by the displayed bitmap.
- Cursor off the external viewport is hidden (`cursorInViewport`), not clamped to the
  crop edge.
- IME on external focus is Phase 2 (see §5).

---

## 4. Owned vs guest UI

### PocketNT-owned surfaces

Styled by `ui::*` tokens and `shell/*.cpp` drawing code:

- Taskbar (`shell/taskbar.cpp`).
- Start menu (`shell/start.cpp`).
- Quick Settings (`shell/quicksettings.cpp`).
- Task switcher (`shell/switcher.cpp`).
- Tray / notification overflow (`shell/tray.cpp`).
- Wallpaper / viewer (`shell/wallpaper.cpp`, `shell/viewer.cpp`).
- Search (`shell/search.cpp`).

### Guest surfaces

`Explorer.exe`, Task Manager and other Win32 programs honour the Windows theme registry
only (`AppsUseLightTheme` / `SystemUsesLightTheme`). PocketNT does not restyle their
client areas; it only sets the registry values (§1) and broadcasts `ImmersiveColorSet`.

### Material fallback

No native DWM API exists in this environment. Approximations:

- Solid fills (`Canvas::fill`, `round`) plus alpha-blended panels
  (e.g. Quick Settings background `0xE6202020`, taskbar `kBar`).
- Dark popup menus via `ui::popup_menu()` (background brush `RGB(43,43,43)`).
- No blur/translucency beyond simple alpha.

### Colour tokens and Fluent neutral palettes

Light palette (from `ui::load_theme()`):

| Token | RGB |
| --- | --- |
| kBar | (243,243,243) |
| kPanel | (255,255,255) |
| kBorder | (200,200,200) |
| kHover | (229,229,229) |
| kActive | (212,212,212) |
| kField | (255,255,255) |
| kText | (27,27,27) |
| kFaint | (96,96,96) |
| kAccent | (0,103,192) |
| kAlert | (255,208,160) |

Dark palette:

| Token | RGB |
| --- | --- |
| kBar | (31,31,31) |
| kPanel | (43,43,43) |
| kBorder | (66,66,66) |
| kHover | (56,56,56) |
| kActive | (66,66,66) |
| kField | (28,28,28) |
| kText | (242,242,242) |
| kFaint | (160,160,160) |
| kAccent | (76,194,255) |
| kAlert | (120,66,24) |

Icons use Segoe Fluent Icons (`ui::symbols()`). Sizes are DPI-scaled through `ui::px()`
(`MulDiv(v, g_dpi, 96)`), with `g_dpi` from `GetDpiForSystem()` / `WM_DISPLAYCHANGE`.

---

## 5. Accessibility, touch, and keyboard

### Touchpad gestures (phone surface)

From `use.md` / `PanelView` gesture handling:

- 1 finger: tap = click; move = scroll or drag title bar; long-press = right click.
- 2 fingers: zoom, pan, scroll.
- 3 fingers: up/down = all windows / desktop; left/right = previous/next window; tap = Start.
- 4 fingers: left/right = snap window to that side; up/down = maximize/minimize; tap =
  notification area.
- Three/four-finger gestures work only while not zoomed and where Android does not
  consume them.

The `threeFingerMenuBox` preference (`display_three_finger_menu`) toggles the three-finger
menu gesture.

### External-focus IME behaviour (Phase 2 design)

Current state: the Android soft keyboard is driven from the phone; the external bar has an
`IME` chip that toggles `panel.showKeyboard(...)`. Composing text is drawn on the
external display via `ExternalOutput.onComposing` / `drawComposing`.

Design intent (Phase 2): when the external display holds input focus, IME composition
should anchor to the external viewport's caret rectangle, route key events through the
external presentation's keyboard capture, and keep the phone as a fallback touchpad.
Until then, IME remains phone-initiated and is mirrored onto the external view.

### Cursor projection rules (EX1 contract)

- The host cursor stays **global** in the combined frame.
- The tablet viewport projects the cursor only when it is inside the crop region
  (`cursorInViewport`); off-viewport cursors are **not** clamped to the crop edge.
- `ExternalOutput.onHostCursor()` computes `cursorInViewport` from the viewport bounds
  and stores a local (viewport-relative) `cursorX/Y`.
- External absolute mouse input adds the viewport origin (`extendOriginX`) exactly once
  (`link.pointer(... + extendOriginX, ...)`); relative captured-pointer input is scaled
  by the displayed bitmap and also adds the origin once.
- `clampCursor()` clamps to the displayed bitmap only (and to `cursorClip`), never to
  the crop edge.
- `drawCursor()` returns early when `!cursorInViewport`.

### Keyboard routing (tablet vs external)

- Tablet: Android keys -> `PanelView`/`ExternalKeyboard`; Back closes keyboard or leaves
  app depending on settings.
- External display: presentation window requests keyboard capture (Android 13+,
  `setKeyboardCaptureEnabled`); `dispatchKeyEvent` forwards gamepad keys and requests
  focus for `PanelView.fromKeyboard`.
- Direct USB/Bluetooth keyboards on the external window keep working when the phone
  screen is off.

---

## 6. Kernel monitor model

### Current: combined-frame Extend

- `the_monitor()` in `kernel/src/win32k/shared.cpp` creates 1 monitor by default; a
  second is created only when `POCKETNT_MONITORS=2`.
- The second monitor has **identical bounds** to the first (`screen_w()` x
  `screen_h()`); `monitor_count()` returns 2 in that case.
- `host.cpp` `arrange()` treats each desktop client's `mon_x/mon_y` as a viewport
  origin on a combined desktop: `sw = max(sw, c->mon_x + c->w)` etc., and
  `own_screen(combinedW, combinedH, dpi)`. So Extend is implemented as one combined
  framebuffer split by origin, not as independent monitors.
- `take_line()` parses the `z` line in both legacy (`z w h dpi`) and extended
  (`z id x y w h dpi`) forms; `mon_id/mon_x/mon_y` are stored on the client.
- Mouse input from a desktop client with a non-zero origin is offset by that origin
  (`take_line`, `m …`).

### Target: true independent monitors

- Distinct monitor bounds per monitor (different origins/sizes/DPI).
- Per-monitor framebuffers and composition.
- Independent capture per monitor (not a combined crop).
- Per-monitor work areas and DPI.

### Protocol: `z` line with monitor id/origin, cursor crossing

- Desktop viewport declaration:
  `z <id> <x> <y> <width> <height> [dpi]` (legacy `z <width> <height> [dpi]`).
- `v <hwnd> <w> <h>` for a single-window view.
- Mouse: `m <x> <y> <buttons> [dx dy]`, with origin applied once in `take_line`.
- Cursor crossing between monitors is handled by the host's global cursor; the client
  reports global coordinates and the host clamps per viewport. (Current implementation
  approximates this; true per-monitor clipping is part of the target.)

---

## 7. Upgrade and migration

### Per-component

| Component | Storage | Default | Idempotence notes |
| --- | --- | --- | --- |
| App theme | `SharedPreferences("app").theme` (int) | `MODE_NIGHT_AUTO` | Re-applied via `Older.themed()` on every launch. |
| Taskbar alignment | Registry `TaskbarAl` + `SharedPreferences("app").taskbar_center` | left (false) | `set_alignment()` writes registry and broadcasts. |
| External mode | `SharedPreferences("app").external_mode` | -1 -> mirror if auto else off | Migration on first read; `setMode()` persists. |
| External auto | `SharedPreferences("app").external_auto` | false | |
| External fill | `SharedPreferences("app").external_fill` | false | |
| Resolution scale/shape/custom WxH | `SharedPreferences("app")` (`PREF_RES_SCALE/W/H/SHAPE/SMOOTH_ZOOM/…`) | 100 / screen / 1280x720 | Applied on next `onSize()` / `syncSize()`. |
| Desktop DPI/scale | derived from above | auto | Recomputed; no stale persisted DPI. |
| Shell theme | Registry `Theme` / `ThemeForPrograms` | follows app | Written only on change. |

### Fresh install vs. update over old rootfs

- **Upgrade contract:** an app update over an old rootfs must launch into a working
  desktop with no manual steps; all installs are idempotent for both updating users and
  fresh installs / rootfs replacement.
- `Session.shell()` checks for `pntshell.exe`; falls back to `notepad.exe` if the shell
  binary is missing, so an older rootfs without the shell still boots.
- `ExternalOutput.mode()` migrates the sentinel `-1` to a concrete mode on first read.
- Settings live in Android `SharedPreferences`, which survive app updates and rootfs
  replacement of the Windows side.
- The shell mutex (`Local\PocketNT.Shell`) ensures a single shell per session even if a
  second instance starts during an update.
- Theme is re-told on every `tellLook()` once the shell appears, so a late-starting
  shell converges.

---

## 8. Validation

Hardware: **Samsung Galaxy Tab A11+ (1920x1200)** + **Android/Google TV 14 Xenon G2K
(1280x720)**. No emulator.

### Mode transitions

| # | Scenario | Expected |
| --- | --- | --- |
| T1 | Off -> Mirror | External shows desktop at 1280x720; phone contains with black bars; no icon clipping. |
| T2 | Mirror -> Extend | Combined frame 1920+1280 wide; external shows right crop; cursor projects only when in crop. |
| T3 | Extend -> Transfer | Phone becomes touchpad; external full 1280x720 desktop; touchpad state normalized. |
| T4 | Transfer -> Off | Desktop returns to phone; external presentation dismissed. |
| T5 | Rapid Off<->Mirror<->Extend<->Transfer | No crash; `onExternalOutputChanged` touchpad flag correct; external bar visibility correct. |

### Icon clipping / DPI

| # | Scenario | Expected |
| --- | --- | --- |
| D1 | Extend on Tab A11+ (external 1280x720) | `autoDpi` returns 96 (w < 2400); desktop icons not clipped; Edge no overlap. |
| D2 | Mirror on Tab A11+ | `autoDpi` uses phone path (not external width); no clipping. |
| D3 | Transfer on Tab A11+ | Same as D2. |
| D4 | External >=2400 px wide | `autoDpi` 120; >=3200 px -> 192. |

### Keyboard

| # | Scenario | Expected |
| --- | --- | --- |
| K1 | Tablet typing in Edge | Android keyboard appears; soft keys row visible. |
| K2 | External USB keyboard | Input reaches Windows; Back leaves app. |
| K3 | Transfer touchpad + external keyboard | Keyboard controls remain; IME chip toggles keyboard. |
| K4 | External presentation keyboard capture (Android 13+) | Keys routed to presentation; no duplicate. |

### Cursor

| # | Scenario | Expected |
| --- | --- | --- |
| C1 | Extend, cursor on phone region | Drawn on phone; hidden on external (not clamped to edge). |
| C2 | Extend, cursor on external region | Drawn on external at correct offset; host cursor global. |
| C3 | External absolute mouse | Origin added exactly once. |
| C4 | Relative captured pointer | Scaled by bitmap; origin added once. |
| C5 | Cursor clip active | `clampCursor` honours clip on both surfaces. |

### Additional checks

- Taskbar center toggle persists across restart and rootfs replacement.
- Theme change (Follow/Light/Dark) propagates to shell and registry; guest apps restyle.
- Quick Settings: Wi-Fi/BT tri-state (on/off/unavailable/unknown), toggle, Settings fallback, keyboard/pointer navigation.
- Sidebar handle (center-left) remains visible and opens Android settings bar in all modes.
- Upgrade over old rootfs boots to desktop without manual steps.


---

## 9. Risks and acceptance

### Risks

- Theme drift between owned and guest surfaces if registry broadcast is missed.
- Icon clipping on high-DPI external displays if `autoDpi()` uses external width in Mirror.
- Cursor projection bugs in Extend if origin is applied more than once.
- Upgrade over old rootfs without `pntshell.exe` (fallback to notepad).
- Storage/CPU limits on coordination host prevent local builds.

### Acceptance

- Light/Dark palettes match Fluent neutrals (dark kBar 0x1F1F1F, kPanel 0x2B2B2B;
  light kBar 0xF3F3F3, kPanel 0xFFFFFF).
- Theme change propagates to shell and guest registry; no spurious flips.
- Taskbar center toggle persists across restart and rootfs replacement.
- Extend mode shows no icon clipping on Tab A11+ (test D1-D4).
- Cursor projects only when in viewport; origin added exactly once.
- Upgrade over old rootfs boots to desktop without manual steps.
