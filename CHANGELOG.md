# Changelog

Every pull request adds its changes under "Next". At the merge into `main` the section takes the
number of the published release (`0.1.<build>`).

## Next

- **AmuletDice**: a second firmware with only the dice (`-DAMULET_DICE=1`), built by the CI
  next to AmuletOS (`amulet-dice.bin`, OTA from `amulet-dice-app.bin`, its own project name so
  the two never update into each other). The dice are the first screen; BOOT, a long press or
  three quick taps open the options, with a reduced Settings (screen, battery, language, Wi-Fi,
  updates, system); PWR tap locks / unlocks, held 8 s powers off. Battery guard at 20 % on the
  first start; no media scan, timers or GPS probe; the Wi-Fi sleeps while the dice are on screen.
- Web installer: choose AmuletOS or AmuletDice before installing.
- Dice: **saved rolls with a name** (keyboard), up to 24: roll, rename, update with the current
  roll, move, delete. The 6 unnamed saved rolls of earlier versions move into the list.
- Dice: the **history** (last 30 rolls) survives a restart (NVS, written a few seconds after the
  last roll).
- Dice: battery on the top of the rim, the last four results on the left arc (tap: history),
  three quick taps open the options (the roll of the first tap is taken back).
- Dice: the screen no longer goes off after the menu time while playing: dimmed after 20 s,
  off after 5 min (setting: 2 / 5 / 10 / 30 min / never) and woken by a touch, locked after 10
  min off. New screen flag `SCR_GAME`.

- Bug report: always through the pendant's own hotspot. On the home Wi-Fi it showed the
  pendant's address there, unreachable from a phone on mobile data or another network. The
  phone joins with the QR code and the page opens by itself with the report (the PIN is added
  for phones on the hotspot); the page reminds to go back to the usual Wi-Fi to send it.
- **Bug report page on the pendant** (Info › Report a problem, or a tap on Last restart): a QR
  code opens a page served by the pendant itself (home Wi-Fi or its hotspot, PIN in the
  address) with the whole report as text, Copy all / Share as a file / Save file: version,
  the record of the last restart, the state now (memory, every task and its free stack,
  battery, microSD, Wi-Fi, GPS, partitions, settings) and the log lines of this run and of the
  run before. It replaces the QR codes to `crash.html` (removed; they could not hold much, and
  a second code scanned in the same Safari tab showed the first one again).
- The log of each run is kept in PSRAM that survives a restart (48 KB, `EXT_RAM_NOINIT_ATTR`):
  after a crash the report shows what happened before it. After a crash, a hang, a watchdog or
  a voltage drop the next start also saves the report to the microSD (`/amulet/.diag`, last 10).
- The crash record keeps 16 return addresses of the crashed core (was 10); screen changes go
  into the log.
- **Optional hardware**: Settings › System › Hardware says whether a speaker is wired and
  whether there is a GPS (automatic by default: the GPS is probed a few seconds after the start
  and the answer remembered). Timer and Morse leave the home ring without a speaker, Trail
  without a GPS; a home shortcut to a hidden app falls back to Settings.
- Info › Last restart: the QR code is now a link to a page of the web installer
  (`crash.html`) that shows the record as text with Copy and Share buttons. The plain record,
  full of digits, made the iPhone camera offer a phone call.
- The restart record tells much more: the three screens before, uptime and time on the screen,
  the last input event, screen-off / sound flags, 10 return addresses of the crashed core and 6
  of the other one (with its task), a0 / sp / a2 / a3 / ps, the crashed task's TCB, saved top of
  stack, stack start and free stack, free heap (now, minimum, largest block, PSRAM) and the
  smallest free stack seen for the main tasks. A long record is split over several QR codes
  (tap for the next one); the page joins them.
- New **Morse** app, ported from the old Gadget with touch instead of the BOOT key: a Koch
  listening course (tap the answer), a sending course and a free key where the whole screen is
  the key, a text played in Morse, the table, speed / Farnsworth / tone settings.
- Morse logic in `core.c` with tests; the decoder now also follows a sender much slower than
  it expected, and a word gap is 7 units (it was 10).
- Audio: notes played once and a key-controlled tone, with less buffering (quicker response).
- Input: an event when the finger leaves, with its exact times.

- Stability: the CPU now stays powered during light sleep. Powering it down (saving and
  restoring its state and the cache tags at every wake) is the most likely cause of the rare
  crashes in the idle task (an illegal instruction, cache errors with no CPU to blame), seen
  after a long time in the Dice app. Sleep costs about 0.65 mA more.
- Crash record: also the exception cause, the faulting address, the core that reported it and
  where the other core was, in Info › Last restart and its QR.

- New **Timer** app: countdown timers set with the bezel, a gallery of the running ones (pause,
  one more minute, start over, rename), named timers kept in the list to start again, and a
  pomodoro (work, short and long breaks). A timer that ends wakes the screen and rings.
- Sound: the speaker works (ES8311 codec, I2S, amplifier only on while playing), with six
  synthesised ringtones. Settings › Sounds: volume, ringtone, ring length, pomodoro lengths.
- The status bar shows the next timer to end.

- Dice: with several d20 the natural 20s and natural 1s are counted ("Natural 20s: 2 · Natural
  1s: 1", also in the history), instead of naming only one of them. A single die still says
  "NATURAL 20!" / "Natural 1".

- Crash record fixes: a cache error (no CPU to blame) made the record itself fail inside the
  panic handler, so the addresses of the real crash were lost. Now the addresses come first, the
  core is checked, and for a cache error the error type (illegal access status), the MMU fault
  address and the access status of both cores are kept and shown in the QR.

- Crash and hang diagnostics (`main/diag.*`):
  - after a crash, the task, the exception and the first return addresses are kept in RTC
    memory (the ESP-IDF panic handler is wrapped). Info › Last restart shows the screen that was
    open, and a tap shows all of it as a QR code;
  - the release now carries `amulet.elf` to decode those addresses;
  - an LVGL task stuck for 45 s (a deadlock) restarts the pendant with a record of what it was
    doing, instead of leaving the screen frozen;
  - the task watchdog restarts on a busy loop that starves the idle task (timeout 10 s).

- Stability and battery (Dice, Tarot): with the screen off, shaking no longer rolls or draws,
  and the shake timer slows from 40 ms to 1 s. Before, the IMU was read 25 times a second
  (no light sleep), and a pendant swinging on the neck rolled on and on, writing to the card
  and the NVS.
- Dice: the rolls for the card are written in batches (with the statistics, every 20 rolls and
  on leaving) instead of one file write per roll; the faces page ignores an unknown die.
- Diagnostics: Info › Last restart says why the pendant was switched off (battery low, button,
  menu), and after a crash, hang or voltage drop which screen was open.

- **Dice**:
  - swipe right now goes to the next die type (rightwards along the row), left to the previous;
  - with 7 or more values (many dice, or advantage) the die outline makes room: the total at the
    top and every value in large rows, readable up to 20d100;
  - **Roll statistics** (options): every die ever rolled is counted per face (NVS, saved every 20
    rolls and on leaving). Each die shows its mean against the expected one; a tap opens the
    faces as bars against the expected line, with a chi-square verdict. A **luck** score
    (0-100, 50 = average) and a reset;
  - with a microSD every roll is also appended to `/amulet/dice/rolls.csv`.
- **Trail**: "Delete saved" becomes "Manage saved": a place can be renamed (keyboard) or deleted.
- `settings_blob_load/save`: other small data in the NVS next to the settings.

- **Trail**: a saved place is shown as a compass. The rose (N/E/S/W and ticks) turns with the
  walker and a needle points to the place, with its name and distance in the middle. Until the
  direction is calibrated the rose is north up and the needle grey.
- GPS start made robust:
  - after leaving and reopening a page the receiver could stay silent (0 satellites), because the
    start command arrived while the module was still stopping. It now waits 1.5 s after a stop;
  - if no RMC sentence comes for 6 s the start command is sent again, and after two tries the
    module is reset;
  - the diagnostics QR counts the starts and the resets.
- While searching, the satellites heard (with a signal) are shown next to those in view: "in view"
  alone also counts satellites that are only predicted. GPS details show used / heard / in view.

- **Trail** replaces the Map app (the vector maps were too heavy to download and to draw):
  - record a walk: a point every 30 s while moving, also with the app closed and the screen
    off (a walking figure next to the clock), saved on the microSD as it grows; continue it
    after a restart or start a new one;
  - **Retrace your steps**: the walked line around the pendant and a dot on the rim toward the
    next point back, with the distance left; direction up once calibrated, north up and a hint
    to walk until then;
  - **Save this place** (a parked car) with a name, then walk to it as the crow flies; saved
    places show their distance in the menu; delete places and the trail;
  - GPS details and the diagnostics QR stay.
- The GPS is reference-counted (`gps_start`/`gps_stop`), so the recorder and a page can share it.
- Removed: vector maps (renderer, Settings › Maps, `tools/maps`, the `maps` workflow). Their
  files in `/amulet/maps` are deleted from the card at start-up.
- Downloads (maps, packs, firmware) keep the screen on: no idle timeout while one runs.
- Stability review:
  - Map: road names are copied for the labels. They used to point into tiles that could leave
    the cache during the same drawing (use after free); the tile cache is bigger (64).
  - Pendant: no crash when the media list changes under the player (upload or delete from the
    phone), and leaving waits longer for the player to stop.
  - Wi-Fi: mode changes from the UI, the Wi-Fi events and the web server are serialised.
  - GPS task stack 6 KB.
- Downloads: the file is synced to the microSD every MB, so after a crash or a power off it
  resumes from there (before, the size of an unclosed file stayed at zero). The download task
  has a bigger stack for the TLS handshakes of the retries, and the DMA buffer is used only
  with plenty of internal RAM left.
- Settings › Maps lists incomplete downloads (name and size) and deletes them. The area list
  shows "Installed", "Incomplete · N%" or the download in progress.
- Info › Last restart: power on, normal restart, crash, hang or voltage drop. After a restart
  during a download it adds how far the download got and the lowest free RAM.
- Downloads: map files are written to the microSD from internal DMA memory in 16 KB blocks
  (from PSRAM the card got them one sector at a time) and the speed in KB/s is shown next to the
  percentage. Firmware updates also keep the Wi-Fi on with the screen off and run without Wi-Fi
  power saving.
- Maps: downloads go on in the background. Leaving the page no longer stops them, the Wi-Fi stays
  on while one runs (also with the screen off), a dropped connection resumes where it stopped
  (HTTP Range, up to 8 tries; a failed download resumes on the next tap) and a toast says when
  the map is ready. Settings › Maps lists the running download with its percentage. Faster:
  no Wi-Fi power saving during the download, bigger TCP window, Wi-Fi buffers and reads.
- GPS: the Wi-Fi is suspended while the GPS is on (its radio sits millimetres away). Satellites
  in view are counted over all constellations, and the strongest signal (dB-Hz) is shown in the
  details and in the diagnostics QR.
- GPS: closing the Map puts the receiver to sleep ($PAIR003) instead of resetting the module,
  for 30 minutes: it keeps the satellites and the next start is quick; then reset as before. On
  start the receiver is woken ($PAIR002) and given the time from the RTC / NTP ($PAIR590).
  Commands are written as in Quectel's I2C note (room at 0xAA510004, length at 0xAA531000,
  bytes to 0x58); the module's answer is kept for the diagnostics.
- GPS details: "Diagnostics as QR", every GPS figure in a QR code to scan and paste.
- GPS details: the last raw RMC and GSV sentences, to see what the module says while it
  finds no satellites.
- GPS: the length is read now; the data request failed (steps 3/4). Like Waveshare's example:
  a 100 ms pause before the request as well, always the whole length the module announced (into
  a bigger buffer), retries; the details page also shows the announced length.
- GPS: every transfer on the shared I2C bus takes a lock now, and the GPS keeps it for its whole
  exchange (command, ~100 ms, answer), so the touch and the other chips no longer talk in the
  middle of it (Waveshare's example has the bus to itself; the answer kept failing at step 2).
- GPS: the length read is tried up to five times (then the whole exchange once more), as the
  module refuses while busy; the details page says how the last read failed (t = timeout,
  n = refused).
- GPS: reading the answer of the LC76G failed every time (step 2 on the details page): it
  stretches the I2C clock longer than the driver's default 2 ms. Up to ~100 ms is allowed now
  for the GPS, and the length read is tried twice.
- GPS: no data came from the LC76G. Now like Waveshare's own example (examples/arduino/
  09_LC76G_I2C): the module's EXIO7 line is left as after power-up while the GPS is on (it was
  driven with a guessed polarity), 100 kHz on the bus and long timeouts. The details page shows
  the link (reads, empty reads, I2C errors and the failing step) to tell where it stops.
- Settings: the blob is saved without the struct's trailing padding (`SETTINGS_LEN`): a field
  added at the end could read an old padding byte as 0. That is what switched reversed tarot
  cards off after the update; they use a new field now (`tarot_no_reversed`, 0 = reversed on).
- Home: the alphabetical ring runs the other way, apps starting with A on the left.
- Map app (-G board): GPS position on vector maps drawn by the pendant (`vmap.c`): continuous
  zoom on the bezel (clockwise in), street names, direction up or north up (long press), battery
  at the top, the arrow and a hint show whether the direction is calibrated or the user should
  walk again with the screen forward. Heading without a magnetometer: GPS course while walking,
  gyroscope turn rate around the vertical in between, drift and gyroscope direction learned on
  the way (`heading_t` in core, with tests). NMEA parser in core. GPS and gyroscope run only
  while the app is open; the GPS time sets an unset clock.
- Vector map format AMV (`core.h`, reader with tests) and converter `tools/maps/make_vector.py`
  (OpenStreetMap .osm.pbf, three levels of detail, clipped and simplified tiles).
- Settings › Maps: continent / country / area with keyboard search, size and free space,
  download, installed maps with delete. `.github/workflows/maps.yml` builds the areas of
  `tools/maps/regions.txt` from Geofabrik every month into the pre-release `maps` with a catalog.
- Settings › System › GPS removed (the Map app switches the GPS on and off).
- Tarot app: 78 round cards in a neon style (22 major arcana drawn one by one, the minor arcana
  with their suit signs), one card or a three-card spread, reversed cards, meanings in Italian
  and English, shake to draw. Secular names for II, V, XV, XX. Orientation in the readings: a
  reversed card is turned upside down with an upright "reversed" label, the spread marks its
  reversed cards, and a reading page gives each position with its card, its orientation and the
  meaning of the side that came out.
- Asset packs: app files (images, texts) are downloaded onto the microSD from the release the
  first time an app needs them (`main/packs.*`, format and reader in `core.*` with tests,
  generators in `tools/packs/`, the CI attaches `*.amp` to every release).
- Home: the apps are in alphabetical order of their names in the current language (the home
  still opens on Pendant); the shortcut setting goes through them in the same order.
- Upload page: every JPEG (photos, GIF and video frames, previews) is made by a small baseline
  encoder in the page instead of the browser's: GIFs uploaded from an iPhone (Safari's encoder)
  showed blue bands on the pendant. Checked against a reference decoder and the pendant's
  decoder (esp_new_jpeg in QEMU).
- Battery: a fuel gauge stuck near 0 % (not learned the battery yet) is always replaced by the
  voltage estimate, even on a half-empty cell.
- Settings › Battery › Power off below: never, 3 % (default) up to 50 %. Under it, without a
  charger, for two checks in a row, a screen says the pendant switches off in 30 s to protect
  the battery, with a button straight to the setting (one more minute to choose). Plugging in
  the charger or lowering the threshold calls it off.
- Pendant, battery: with the screen off nothing is read or decoded and the player checks only
  every 150 ms; animations run at full CPU speed only while reading and decoding each frame
  (the wait until the next frame is at the low clock / light sleep); a still image is checked
  every 100 ms instead of 40. Locked with PWR, the IMU is not read and the UI housekeeping
  timer runs once a second instead of five times.
- Pendant: *Content* setting (images and videos / images only / GIFs and videos only) and a
  slideshow interval for each (default 10 s, 60 s, 20 s). BOOT's next media follows the content
  too; a media opened from the gallery is still shown as chosen.
- Calendar: the rings now turn with the bezel (later days, months and years sit
  counter-clockwise, so turning clockwise brings them to the window); before they ran the
  other way. Swipe down now moves the active ring inwards (days → months → years), as the
  window reads from top to bottom; swipe up goes back out.

- Settings › Pendant › Plays: *Single media* (BOOT for the next one) or *Slideshow* (every media
  in turn, after the interval; an animation always plays to the end of a loop first). Before,
  only the gallery could switch it (tap / double tap), so the interval seemed to do nothing.
- Calendar app: days, months and years on three concentric rings with a window at 12 o'clock,
  the bezel turns the active ring (months and years follow), swipe changes it, tap on the date
  opens the day page, long press goes back to today. Italian national holidays (Easter computed,
  4 October from 2026) as non-working days, ISO week, day of the year, days from today.
- A 17 px font for small labels; calendar icon.
- `ROADMAP.md`: the apps decided, the ideas and the known issues.

- Battery: a "~" before the percentage (clock, quick panel, Settings › Battery, Info) while it
  is estimated from the voltage because the fuel gauge has not learned the battery yet; the
  gauge takes over again once it is within 15 points of the voltage.
- Battery: a new battery is learned again by itself. Changing the capacity in Settings, or
  plugging a battery in while on USB, restarts the PMU fuel gauge (the voltage is used until it
  agrees again).
- Clock: stays on (Settings › Screen › Clock always on, on by default). Untouched for the
  auto-off time it dims to a third of the brightness (a sixth at night), the seconds ring stops
  and the Wi-Fi sleeps; a touch or a button brings it back. A night window set to "screen off"
  still turns it off. The text moves a few pixels every minute against burn-in. Touch only
  wakes it from the dimmed state (no swipe back, no quick panel): BOOT leaves.

- Battery: when the PMU fuel gauge is far from the voltage (a new battery it has not learned
  yet showed 0 % at 4.09 V) the percentage comes from the voltage; warnings and the
  low-battery power off use the corrected value.
- Home: a fixed shortcut at 6 o'clock between the two horizon strokes, any app of the ring
  (Settings by default, Settings › Screen › Shortcut at the bottom). The ring now fades out a
  little earlier to leave it room.
- Menus: a name too long for the circle scrolls after resting on it for 1.5 s.
- Upload page: the name field is read-only until tapped (iOS kept opening the keyboard);
  a new file clears the crop view first; videos are started right away so Safari loads them
  (the previous GIF stayed on screen until play was pressed).

## 0.1.15


- Upload page: Delete asks for confirmation inside the page (tap twice); the browser's own
  dialogs never showed in the mini browser of the pendant's hotspot, so Delete did nothing.
- Upload page: no focused field is left behind after the PIN (the keyboard kept opening);
  "Done" closes the keyboard on the name field.

## 0.1.12


- Display: windows sent to the panel always start on an even row. An odd chunk height made
  the CO5300 shift the next window and left two rows of old pixels on screen (the dotted line
  through texts on the home screen, gallery and dice).
- Dice: new gestures: swipe left / right = die type, bezel = number of dice, swipe up / down =
  roll mode, BOOT leaves the app.
- Dice: Daggerheart duality roll (2d12 Hope and Fear, with Hope / with Fear, doubles are a
  critical, +d6 / -d6 for advantage / disadvantage, modifier).

## 0.1.9

- Battery: settings for the capacity (charge current at ~0.5 C) and charge to 90 %; warnings
  at 15 % and 7 %, power off at 3 %; PMU cut-off at 3.2 V.
- Power saving: CPU frequency scaling (80-240 MHz) with automatic light sleep, panel sleep with
  the screen off, LVGL tick without a 2 ms timer, slower input polling when only the buttons
  matter, Wi-Fi paused in pendant mode and with the screen off. Lower default brightness and
  menu timeout.
- Launcher: endless ring with a horizon at the bottom where apps fade out and come back from
  the other side; "App list" setting to loop or stop at the ends. The icons follow the finger
  (no more jump of the app on the back of the ring).
- No LVGL transforms, whole-object opacity or screen fades any more (extra layers: they tore on
  the panel and cost CPU): gallery previews are made round and small once in memory, the die
  rattles instead of spinning.
- Dice: the bezel follows the finger along the die types.
- Upload page: GIFs and videos play while you crop them, the whole picture is visible with the
  part outside the circle dimmed; GIFs are decoded by the browser itself when it can, and the
  built-in decoder no longer paints missing pixels of a damaged frame (half-coloured frames).


## 0.1.6

- Dice app for D&D: d4 to d100 on the bezel, up to 20 dice, modifier, advantage /
  disadvantage, natural 20 / natural 1 highlighted, tap or shake to roll, saved rolls,
  history of the last 30 rolls, ability scores (4d6 drop the lowest, with modifiers).

## 0.1.3

First version of AmuletOS.

- Launcher for the round screen: apps on a ring along the edge, turned with a virtual bezel.
- Gestures: swipes, tap, double tap, long press, bezel, pull-down quick panel; BOOT and PWR with
  hold rings (BOOT 2 s home / leave pendant mode, PWR 5 s power off).
- Pendant mode: one media in a loop or a slideshow, touch off, screen-off timer, wake on movement
  (IMU), night mode (dim or off), separate brightness.
- Gallery with round previews; show, slideshow from here, delete.
- Upload page served by the pendant (PIN protected): crop to the circle, GIF and video
  conversion to AMJ in the browser, previews, delete. Own hotspot when there is no Wi-Fi.
- Wi-Fi: setup from the phone (hotspot + captive page) or with the round on-screen keyboard.
- Clock (NTP + RTC), Info, Settings (screen rotation for the case, accent colours, Italian /
  English, time zone).
- OTA updates from the GitHub releases with automatic rollback; CI builds, tests, releases and
  publishes the web installer.
- Tools: screen simulator with layout check, mock device for the web pages, native tests.
