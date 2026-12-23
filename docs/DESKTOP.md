# The desktop plan: all 110 features

What the plan asked for, and where each one stands in version 0.5.

**56 done, 32 partly, 12 not yet, 7 need hardware support** (sound, vibration, or volume, which Chiral has no drivers for), and 3 changed on purpose: the plan had a Mac-style dock and top bar, and Chiral has a normal taskbar instead.

## Motion basics

| | Feature | Status | Notes |
|---|---|---|---|
| 1 | Springs, not fixed timers | Done |  |
| 2 | Two spring presets | Done | Playful bounces a little more than the spec |
| 3 | Time limits | Partly | Springs decide the time. The limits aren't measured |
| 4 | Exits faster than entrances | Done |  |
| 5 | Interruptible animations | Done |  |
| 6 | Momentum carries over | Done |  |
| 7 | Things grow from their source | Done |  |
| 8 | Matches the refresh rate | Done | Up to 100 pictures a second |
| 9 | Reduce Motion setting | Done |  |
| 10 | Animation speed slider | Done |  |

## Actions that feel good

| | Feature | Status | Notes |
|---|---|---|---|
| 11 | Delete | Done |  |
| 12 | Bulk delete | Done |  |
| 13 | Undo pill | Done |  |
| 14 | Undo in reverse | Done |  |
| 15 | Empty trash | Done |  |
| 16 | Drag lift | Done | 10% bigger, not 4% |
| 17 | Drag tilt | Not yet | Needs drawing that can rotate |
| 18 | Multi-drag stack | Done |  |
| 19 | Drop targets | Partly | The Trash swells. There are no folders yet |
| 20 | Failed drop | Done |  |
| 21 | Copy confirmation | Partly | A message says Copied. The icon doesn't change |
| 22 | Rename in place | Done |  |
| 23 | Live reordering | Not yet |  |
| 24 | Button press | Done |  |
| 25 | Error shake | Done | For a name that can't be used. There are no passwords |

## Haptics and sound

| | Feature | Status | Notes |
|---|---|---|---|
| 26 | Trackpad ticks | Needs hardware support |  |
| 27 | Three haptic types | Needs hardware support |  |
| 28 | Visual fallback | Partly | The snap preview and spring bounce do this job |
| 29 | Controller rumble | Needs hardware support |  |
| 30 | Small sound set | Needs hardware support |  |
| 31 | Volume tick | Needs hardware support |  |
| 32 | Separate switches | Partly | Only animations, because there are no sounds yet |

## Windows

| | Feature | Status | Notes |
|---|---|---|---|
| 33 | Snap zones | Done | Thirds are in the layout picker |
| 34 | Magnetic edges | Done |  |
| 35 | Shared resize | Done |  |
| 36 | Snap layout picker | Done |  |
| 37 | Minimize into the dock | Done | In a straight line, not a curve |
| 38 | Overview | Partly | Typing opens search instead of filtering |
| 39 | Alt-Tab with live previews | Partly | Shows icons, not live pictures |
| 40 | Workspaces that follow your fingers | Partly | Three desktops, with keys or clicks. No touchpad driver yet |
| 41 | Picture-in-picture | Done |  |
| 42 | Remembered positions | Done | One monitor only |
| 43 | Focus cue | Done |  |
| 44 | Easy grab areas | Done | The border is 5 px. Super+drag works anywhere |
| 45 | Window groups | Not yet |  |

## Dock and top bar

| | Feature | Status | Notes |
|---|---|---|---|
| 46 | Centered dock | Changed on purpose | A normal taskbar with a start menu |
| 47 | Subtle magnification | Changed on purpose | A normal taskbar doesn't do this |
| 48 | Launch feedback | Done | The icon hops |
| 49 | Running dots | Done | Lines instead of dots. Each app has one window |
| 50 | Hover previews | Done |  |
| 51 | Progress on icons | Not yet |  |
| 52 | Smart auto-hide | Not yet |  |
| 53 | Slim top bar | Changed on purpose | The clock and status are on the taskbar |
| 54 | Adaptive bar | Not yet |  |
| 55 | Jump lists | Done |  |

## Search and launcher

| | Feature | Status | Notes |
|---|---|---|---|
| 56 | One key opens everything | Done |  |
| 57 | Instant results | Done | Shown in the next picture on screen, not timed |
| 58 | Forgiving search | Done |  |
| 59 | Inline answers | Partly | Math and units. No time zones, because the clock doesn't know yours |
| 60 | Commands in plain words | Partly | Dark, light, Link, restart and more |
| 61 | Learns your habits | Done | Kept on this computer only |
| 62 | App grid | Partly | A grid in the start menu, without folders or pages |

## Widgets

| | Feature | Status | Notes |
|---|---|---|---|
| 63 | Snap-to-grid widgets | Partly | Two sizes |
| 64 | Starter set | Partly | Clock, calendar, to-do, and system |
| 65 | Widgets you can use | Done | To-do |
| 66 | Edit mode | Partly | Drag to move, right-click to resize or remove. No wiggle |
| 67 | Resizing reveals more | Done |  |
| 68 | Rolling numbers | Done | Clock |
| 69 | Fade behind work | Not yet |  |
| 70 | Low power cost | Done |  |

## Look

| | Feature | Status | Notes |
|---|---|---|---|
| 71 | One spacing scale | Partly | Mostly followed, not checked everywhere |
| 72 | Nested corners | Done |  |
| 73 | One interface font | Done |  |
| 74 | One icon family | Done |  |
| 75 | Accent from wallpaper | Partly | You choose from five colors |
| 76 | True light and dark themes | Done |  |
| 77 | Theme crossfade | Done |  |
| 78 | Layered shadows | Partly | Two layers and two heights |
| 79 | Cheap blur | Done |  |
| 80 | Time-of-day wallpaper | Done | Four times of day |
| 81 | Mirror motif | Partly | Only the logo. The wallpaper molecules were taken out on purpose |
| 82 | Sharp scaling | Partly | 100% or 200%, chosen by screen size |

## Notifications and quick settings

| | Feature | Status | Notes |
|---|---|---|---|
| 83 | Slide-in cards | Done |  |
| 84 | Grouped by app | Not yet |  |
| 85 | Act in place | Not yet |  |
| 86 | Quick settings panel | Partly | Dark mode, Link, motion, glass, and do not disturb. The rest need drivers |
| 87 | Stretchy sliders | Needs hardware support |  |
| 88 | Focus modes | Partly | One switch, no schedule |
| 89 | Slim volume popup | Needs hardware support |  |

## Easy to learn

| | Feature | Status | Notes |
|---|---|---|---|
| 90 | 60-second welcome tour | Done |  |
| 91 | Windows or Mac style | Partly | Button side is in Settings. There are no shortcut styles |
| 92 | Shortcut overlay | Partly | One list for every app |
| 93 | Useful tooltips | Partly | Names only |
| 94 | Searchable settings | Done |  |
| 95 | Instant apply | Partly | Everything applies at once. There are no display changes to undo |
| 96 | Helpful empty states | Done |  |
| 97 | Plain error messages | Partly | They say what happened and why, without a button |
| 98 | Undo almost everywhere | Partly | Files and notes. Not window layouts |

## Finished, ready-made feel

| | Feature | Status | Notes |
|---|---|---|---|
| 99 | Seamless boot | Partly | A logo fades into the desktop, but text shows before it |
| 100 | Login to desktop | Not yet | There are no user accounts yet |
| 101 | Core apps included | Partly | No photos or screenshots app |
| 102 | Quick Look | Done |  |
| 103 | Screenshot flow | Not yet | Files can be 32 KB at most, too small for a picture |
| 104 | Clipboard history | Done | Text only |
| 105 | Skeleton loading | Not yet | Nothing takes long enough to need it |
| 106 | Session restore | Done |  |
| 107 | Accessibility | Partly | High contrast and mostly keyboard control. No screen reader |

## Only on Chiral OS

| | Feature | Status | Notes |
|---|---|---|---|
| 108 | Chiral Link handoff | Partly | Files, off the right edge. Not windows |
| 109 | Linked clipboard | Done | Without the flash |
| 110 | Auto performance tiers | Partly | Checks if frosted glass is fast enough, nothing else |
