# FullImmersion

A 3D desktop that Milk and her agents share: real programs placed anywhere around you, plugins for everything,
live visualizations of what's going on, flat on the monitor or in VR.

The plan: [FullImmersion: architecture and MVP plan](https://claude.ai/artifact/1mgSyaGALos9mCNwsMe4Y3)

## Where it stands

**M1, the flat room** (`FullImmersion.exe`): a 3D room over your monitor with your real windows pinned round you.

| Do | How |
|---|---|
| Spawn menu | **Tab** (after clicking empty space) or right-click empty space: categories down the side, a search, and tiles for your windows, your screens, the TV, the boards, the shops, every shop's programs and the room's settings. Click a tile and it comes to your hand; click again to put it down (the wheel takes it nearer or further). Esc, Tab or a click outside closes it |
| Pin a window | Spawn menu, **Windows**, its tile |
| Use a window | Just point at it: click, scroll, right-click and type as usual |
| Move a panel | Drag the bar under it |
| Resize a panel | Scroll on the bar (Shift+scroll: nearer or farther) |
| Panel menu | Right-click the bar (bigger, smaller, closer, farther, 1:1, unpin) |
| Look round / zoom | Drag empty space / scroll on empty space |
| Hide or show the room | Ctrl+Alt+F |
| Quit | Ctrl+Alt+Q |

The layout is saved to `%APPDATA%\FullImmersion\layout.json` and windows are found again by program and title
when it starts. A log is kept beside it.

How the mouse reaches a real window: the window is slid behind the room so the point you're on sits under the
cursor, and the room keeps a one-pixel hole at the cursor's tip (`src/app/passthrough.h`).

**M2, the room in the headset** (`FullImmersion.exe --vr`, SteamVR running, headset on when it starts): the
same room and layout around you, each window its own OpenXR quad layer so text stays sharp. A small window on
the monitor mirrors what you see; right-click it to pin a window or quit.

| Do | How (Index controllers) |
|---|---|
| Use a window | Point at it: trigger is its left button, A its right button, the stick scrolls it |
| Carry a panel | Grip on it (or trigger on its bar), move your hand, let go |
| Nearer or farther / bigger or smaller | While carrying: stick up and down / left and right |
| Pin a window, quit | Right-click the mirror window on the monitor; Ctrl+Alt+Q |

The cursor follows the hand that last clicked. A window partly off screen is slid on when you point into the
part that's off, so the click lands. The log notes frames per second and our own time per frame every 5 s.

**Claude artifacts in the room**: right-click empty space, **Claude artifacts**: your gallery on claude.ai, the
link you copied, or one you opened lately. Each opens on a panel of its own, a real web page (Edge WebView2) you
point at, click, scroll and type into like any window; a link that opens a new tab opens on a panel beside it.
Sign in to claude.ai once in one of them (it's remembered in `%APPDATA%\FullImmersion\web`). Right-click its
bar: Reload (F5 works too, for an artifact just republished), Back, page size, copy its link, open it in your
browser, Close. Panels keep their page in the layout and open again next time. Agents can put one up with
`POST /artifact {url}` (`room_artifact` over MCP; claude.ai links only). The pages' windows sit off the side of the
desktop and off the taskbar, and Chromium is told not to stop drawing them while covered.

**The gallery: Hydrus on your walls** (`src/app/gallery.h`): spawn menu, **Gallery**, **Browse Hydrus**. A board
comes up with your feeds down its side: your inbox (where subscriptions' new files land), the last day's
imports, the archive, everything, a shuffle, your own searches, and every page open in Hydrus (subscription
and downloader pages among them, marked ▤). Scroll the thumbnails; type tags (`fox, white fur`) and Enter to
search. Click one and it comes to your hand; click again to put it down. Pushed against a wall it hangs flat on
it, against a table it lies on it, and it stays there, in `%APPDATA%\FullImmersion\gallery.json` (in the map's
own metres, so it's there next time whichever way the desk faces). Stills show as they are, gifs play, videos
loop silently. Drag a picture (or its handle) to move it, scroll on it to resize, right-click it for Bigger,
Smaller, Sound (videos), Show it in Hydrus (opens a page there with just that file) and Take it down. Hung
pictures show and carry in the headset too; the browser is on the monitor for now, like the spawn menu.

The first time, **Connect to Hydrus**: in Hydrus open *services > review services > client api > add > from api
request*, click Connect, and approve "FullImmersion" there (it asks for *search for and fetch files* and *manage
pages*). The key is kept in `%APPDATA%\FullImmersion\hydrus.json`, with the API's address and any searches of
your own as feeds (`{"name": "Foxes", "tags": ["species:fox", "system:archive"]}`; spawn menu, **Edit my feeds**).
Hydrus is only ever asked over its Client API on this PC; nothing in it changes except a page opened when you
ask to show a file there. `FullImmersion --headless 40 --gallery-pictures <prefix>` (with `FI_DATA_DIR` set to a
test folder) writes the browser and a few hung files as PNGs, for checking it unseen.

**M3, agents in the room** (any mode): agents come in through a door on `127.0.0.1` (port 7717 up; port and a
fresh token in `%APPDATA%\FullImmersion\agent_door.json` each time the room starts). They can read the scene,
pin, move, unpin and arrange panels, leave notes, say what they're doing, and get a PNG of the room. They show as
name cards floating over the panel they're working on. They can't click or type into your windows: those routes
are refused by name. The routes are listed in `src/core/agents.h`; `tools\fi.ps1` calls them, e.g.

```
tools\fi.ps1 GET /scene
tools\fi.ps1 POST /arrange '{"panels": ["docs", "code", "terminal"], "around": 0}' -Agent Ada
tools\fi.ps1 GET "/look?yaw=0&w=1280&h=720" -Out room.png
```

For the Switchboard (or any MCP client), `tools/fi-mcp.js` is the same as an MCP server over stdio, no
dependencies: add a plug on PLUGS with command `node` and args `E:\FullImmersion\tools\fi-mcp.js`, and agents
whose card allows it get `room_scene`, `room_look`, `room_arrange` and the rest. They pass their own name as `as`.

`tools\e2e_m3.bat` tests the door and the MCP server end to end (it never touches the mouse or keyboard).

**Your phone: Discord in your hand** (any mode): pull it out anywhere and it shows the Discord desktop app's
window, live, and you use it like any panel (point, click, scroll, type once you've clicked into it). If Discord
is in the tray or minimised it's brought back; if it isn't running it's started. Held landscape, since Discord's
window is wide.

| Do | How |
|---|---|
| Out, up to your face, away | P (after clicking empty space, so the room has the keys), or Ctrl+Alt+P anywhere |
| Headset | Left hand's A (pointing at nothing) takes it out or puts it away; it sits in your left hand. Point the right hand at it: trigger clicks, A right-clicks, the stick scrolls |

The pose is `src/core/phone.h` (tested in `fi_tests`); finding and capturing Discord is `src/app/phone_screen.h`.

**Moving things** (any mode): everything standing in the city has a handle under it, as a panel does: the TV,
the bank and task boards (and any other board), and each shop's board. Grab the handle (click and drag, or the
trigger or grip in the headset) and carry it; the wheel (or the stick) pushes it away or brings it near; pressed
against a wall, a table or a ceiling it lies flat on it. Let go and it stays there, next time too (the TV in
`tv.txt`, boards in the boards folder's `places.json`, shops in `shops.json`). The spawn menu's **Room**, **Tidy my
screens**, puts every window panel in neat rows ahead of you.

**The radios** (any mode): two radios stand beside the desk, music on the left, videos on the right. Click one
(or the trigger) and it comes on; click its power button to switch it off. The other buttons: the next station,
the song or video before, play/pause, the next one. The wheel on a radio is its volume. The music radio plays your
YouTube Music (your likes, your supermix); the video radio plays your YouTube (what it recommends you, your
subscriptions, watch later) on the TV, whose remote then drives it. Nothing runs in a browser: FullImmersion plays
them itself with libmpv, and yt-dlp finds the streams. `tools\get_radio_parts.ps1` puts both in
`%APPDATA%\FullImmersion\radio\`. Sign in once from the spawn menu's **Radio**, **Sign in to YouTube** (a page in
the room); the sign-in is kept for yt-dlp in that folder's `cookies.txt`. Until then they play stations made from
searches. The stations are yours to change in `radio.json` (the spawn menu's **Edit the stations**): a station
plays YouTube links, `mix:<video id>` (YouTube's own radio from that song), `search:<words>`, `new:<words>`, or `liked-music`, `supermix`, `recommended`,
`subscriptions`, `watch-later`, `liked-videos`, `history`. They're carried by the handle under them like the TV,
and where they stand, their stations and volumes are kept in `radio.txt`. `--radio music` (or `video`, or `both`) starts with them on.

**Live editing**: no restart for a change. FullImmersion runs from a copy of itself (in
`%LOCALAPPDATA%\FullImmersion\run`), so the exe you started can be rebuilt while you're in the room; once the new
one is written, it starts by itself, where you stood (third person, zoom and the room hidden or shown, too), and the
old one closes. Files are read again a second after they're saved: `layout.json` (its screens and scene; where you
stand is kept), the city's map and textures, the footsteps, the NPCs' body, `shops.json`, the boards and your RZ
look. `--no-live` (or `FI_NO_LIVE` set) runs it in place as before.

**Shops** (any mode): signs standing round the city, each a menu board of programs, folders, links and scripts.
Point at a line and click (or pull the trigger): it opens, and the window it opens comes up as a panel in front
of you. The list is yours, in `%APPDATA%\FullImmersion\shops.json`, written with a starter set the first time
(a workshop of dev tools, a script kiosk, an arcade, a records office and comms) and read again whenever you save
it; the format is at the top of `src/core/shops.h`.

| Do | How |
|---|---|
| Open something | Click its line on a shop's board |
| Move a shop | Spawn menu, **Things**, its tile: it comes to your hand |
| Change what's sold | **Shops**, **Edit the shop list**: add a line with `name` and `run` (a program, folder, link or script) |
| Add a script | Drop a `.ps1`, `.bat`, `.cmd`, `.py` or `.js` in `%APPDATA%\FullImmersion\scripts`: it shows on the Script Kiosk |

Scripts open in a console that stays up (`"keep_open": false` closes it); `"admin": true` asks Windows for
administrator rights; `"pin": false` leaves the window where Windows puts it. Agents can read the list
(`GET /shops`) but can't open anything from it.

**Boards: the bank and the task board.** Two big signs stand in the neon hall by the desk: the bank on the glass
shop's front (balances, this month in and out, recurring payments, from Era Context) and the task board on its side
along the street (the work under way, and the agents in the room now). Each shows how old its data is and turns
amber when it hasn't been refreshed in a while.

Their data is files on Milk's PC, never in git: `%APPDATA%\FullImmersion\boards` and the repo's `local\boards`
(ignored). A scheduled Claude task with her Era Context connector writes Era's own answers there every 3 hours
(`era\accounts.json`, `era\recurring.json`, `era\cashflow.json`) and `tasks.json`; the app reads the folders every
few seconds and makes the boards itself (`src/core/boards.h`). The app holds no keys and calls nothing outside the
PC. A bank board built from Claude's Personal Finance can be dropped in as `finance\bank.json` (the board shape in
`src/core/boards.h`); when it's there it replaces the bank made from the `era\` files. `places.json` there moves a board (`{"bank": {"x", "y", "z", "yaw", "width"}}`, metres round the desk). Agents
can put up boards of their own through the door: `POST /board`, `POST /unboard`, `GET /boards`.

**The Library, in the mind space** (Home, then **L**): every project's wiki in one place, `E:\Library`, a wing per
project (`rz` is the Switchboard's wiki, which writes there; `fullimmersion`, `life` ...), stands in the middle of
the mind space as bookcases round a reading table. A book per page, its spine the shelf's colour and as thick as
the page is long; a page untouched for a month gathers dust and greys, after three months it leans. The pile's
loose notes lie as papers on the table. Point at a book for its card; click to read it (two facing pages: click
the right page, the wheel or Right to turn on, Left back, Esc to close); right-click to follow its links, see what
links to it, open it in Notepad or show it in Explorer; Ctrl+F (or F3) finds books, which glow and lean out of their
shelves. It's read on a thread and again whenever the folder changes. Elsewhere: `FI_LIBRARY` or
`%APPDATA%\FullImmersion\library_root.txt`. Agents: `GET /library`, `/library/book?id=`, `/library/search?q=`,
`POST /library/show`, `POST /library/open` (`library_*` over MCP). The plan it's part of: [FullImmersion as the one hub](https://claude.ai/artifact/UW9AeyxomnE8TwnMHUjMxQ).

**S0, the spikes** (done). Three small programs that proved the hard parts on Milk's PC (Windows 11, RTX 3060,
Bigscreen Beyond on SteamVR) before the real app is built:

| Spike | Proves | Run |
|---|---|---|
| `s1_capture` | A real window captured live into a GPU texture (Windows.Graphics.Capture) | `s1_capture --list`, `s1_capture notepad 5` |
| `s2_quad` | That window as an OpenXR quad layer in the headset, written only when it changes | `s2_quad notepad 30` (SteamVR running) |
| `s3_input` | A point on the panel becomes a click and typing in the real window, checked by capture | `s3_input notepad --click 0.5 0.5 --type "hello"` |

## Build (Windows)

Visual Studio 2026 with the C++ workload and a Windows 11 SDK. The first configure downloads the OpenXR SDK.

```
cmake --preset windows
cmake --build --preset release
build\Release\FullImmersion.exe
build\Release\fi_tests.exe
```

On other systems only the core and its tests build (`cmake -S . -B build && cmake --build build && ctest --test-dir build`).

Each spike saves its pictures under `out\` in the folder it runs from.
