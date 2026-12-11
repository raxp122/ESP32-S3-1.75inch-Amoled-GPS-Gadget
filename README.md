# AmuletOS

**A wearable pendant for the Waveshare ESP32-S3-Touch-AMOLED-1.75**: a round 466×466 AMOLED
screen worn as a necklace that shows your photos, GIFs and videos. Media are sent from the
phone over Wi-Fi, cropped to the circle right in the browser. Comes with a launcher designed for
the round screen, gesture controls with a virtual bezel, Wi-Fi setup from the phone and
over-the-air updates from the GitHub releases.

<p>
<img src="docs/img/home.png" width="200" alt="Launcher">
<img src="docs/img/gallery.png" width="200" alt="Gallery">
<img src="docs/img/pendant.png" width="200" alt="Pendant mode">
<img src="docs/img/upload.png" width="200" alt="Upload">
</p>

*Screenshots from the simulator (`tools/sim`), outside the circle there is no screen.*

**Two firmwares from the same code**: *AmuletOS* (every app) and *AmuletDice* (only the dice,
straight at power on, built for battery life: see [AmuletDice](#amuletdice-only-the-dice)). The
web installer lets you pick one; each updates itself from its own release file.

## Hardware

- [Waveshare ESP32-S3-Touch-AMOLED-1.75](https://www.waveshare.com/esp32-s3-touch-amoled-1.75.htm)
  (also the -B and -G variants): ESP32-S3R8 (8 MB PSRAM), 16 MB flash, CO5300 AMOLED,
  CST9217 touch, AXP2101 PMU, PCF85063 RTC, QMI8658 IMU, microSD slot, ES8311 audio codec.
- Optional: a small speaker on the board's speaker connector, for the timer ringtones.
- A **microSD card formatted FAT32**: the media live there.
- A LiPo battery on the board's battery connector for wearing it.
- An enclosure that leaves both buttons (**BOOT** and **PWR**) reachable.

The GPS of the -G variant is used by the Trail app (and kept in reset otherwise).

**Optional hardware.** Apps that cannot work without a part leave the home ring when it is
missing: **Timer** and **Morse** need the speaker, **Trail** needs the GPS. The GPS is detected
by itself a few seconds after the start (the answer is remembered, so the next start already
knows). The speaker cannot be detected (the codec is on every board, the speaker only hangs off
its amplifier): say it in **Settings › System › Hardware**, where the GPS can also be forced
on or off. Apps that only use them sometimes stay, without sound or position.

## Install

### First time: over USB

1. **Web installer** (Chrome or Edge on a computer): open the GitHub Pages site of this
   repository, choose *AmuletOS* or *AmuletDice*, connect the board by USB and press *Connect & install*. The site is published by
   the CI at every push to `main` (once: *Settings › Pages › Source = GitHub Actions*).
2. **Or esptool**, with `amulet.bin` from the [latest release](https://github.com/raxp122/ESP32-S3-1.75inch-Amoled-GPS-Gadget/releases/latest):

   ```bash
   esptool.py --chip esp32s3 write_flash 0x0 amulet.bin
   ```

   (`amulet-dice.bin` for AmuletDice.)

If the computer does not see the board: another USB cable (many only charge), or hold BOOT while
plugging it in.

### Afterwards: over Wi-Fi

Every push to `main` builds a release (`0.1.<build>`). The pendant checks for it when it gets
internet (it shows a notice) and installs it from **Settings › Updates › Firmware** (tap to
check, tap twice to install). A new firmware that fails to start rolls back to the previous one
by itself. Settings sit at the end of the flash and media on the microSD: updates never touch them.

## First start

1. Insert the microSD card.
2. **Wi-Fi**: Settings › Wi-Fi › **From your phone**. The pendant opens a hotspot
   (`AmuletOS-XXXX`) and shows a QR code: scan it, the setup page opens by itself, pick your
   network and type the password. Alternatively Settings › Wi-Fi › Network lists the networks and
   shows a keyboard on the round screen.
3. **Upload**: open *Upload* on the pendant and scan the QR code with the phone (same Wi-Fi).
   Enter the 4-digit PIN shown on the pendant, choose photos, GIFs or videos, drag and pinch to
   frame them in the circle and send. Without Wi-Fi the pendant opens its own hotspot and the QR
   code joins it first.
4. **Wear it**: press **BOOT** on the home screen, or tap a media in the *Gallery*.

## Controls

The interface is made for a round screen: the current item sits in the middle, the edge works
like the bezel of a watch.

| Gesture | Action |
|---|---|
| Slide along the edge (virtual bezel) | turn the launcher ring (the icons follow the finger), scroll lists and the gallery, change values |
| Swipe up / down | next / previous item |
| Swipe left | next item (gallery, launcher) |
| Swipe right | back |
| Tap | open / select; in lists tap the item above or below to move to it |
| Double tap | gallery: slideshow starting from this media |
| Long press | gallery: actions (show, slideshow from here, delete) |
| Swipe down from the top edge | quick panel: brightness on the bezel, pendant, lock, Wi-Fi |

| Button | Action |
|---|---|
| **BOOT** | back; on the home screen: pendant mode; in pendant mode: next media |
| **BOOT** held 2 s | home; in pendant mode: leave it (a ring shows the progress) |
| **PWR** | screen off and **locked** (touch and BOOT ignored) / screen on |
| **PWR** held 5 s | power off (red countdown ring); PWR turns it on again |

On USB power the PMU keeps the board running after a power off: unplug the cable.
After 10 s the AXP2101 cuts the power on its own, even if the firmware is stuck.

### Pendant mode

Full screen, the touch is off (it rubs against clothes), only the buttons work:
**BOOT** = next media, **BOOT held 2 s** = back to the menus, **PWR** = screen off/locked.
Either **one media in a loop** (tap in the gallery) or a **slideshow** (double tap, or *Slideshow
from here*). Settings › Pendant:

- *Plays*: *Single media* (BOOT for the next) or *Slideshow* (the gallery's tap / double tap
  set it too); an animation in a slideshow always finishes its loop before the next media
- *Brightness* of the pendant (separate from the menus)
- *Content*: *Images and videos*, *Images only* or *GIFs and videos only* (if the card has none
  of that kind, everything is shown). It applies to the slideshow and to BOOT's next media.
- An *Interval* for each content choice (5 s to 30 min): mixed 10 s, images 60 s, GIFs and
  videos 20 s by default; and *Shuffle*
- *Screen off after* (never, 5 min to 4 h) and *Wake on movement*: the timer counts from the last
  movement (IMU) and moving wakes the screen again
- Settings › **Night**: from/to hours, dimmed or screen off at night (a button press keeps it on
  for a minute)

<p>
<img src="docs/img/quick.png" width="180" alt="Quick panel">
<img src="docs/img/settings.png" width="180" alt="Settings">
<img src="docs/img/keyboard.png" width="180" alt="Keyboard">
<img src="docs/img/clock.png" width="180" alt="Clock">
</p>

### Launcher

The apps sit on a ring along the edge, in alphabetical order (A towards the left), the selected one at 12 o'clock. At 6 o'clock two
small strokes mark a horizon: apps sliding towards it fade out and new ones come in from the
other side, so the list has room for any number of apps. Settings › Screen › **App list**:
*Loops* (after the last app comes the first again) or *Stops at the ends* (at the first or last
app that half of the circle stays empty). Between the two strokes sits a fixed **shortcut** to
any app, Settings by default (Settings › Screen › Shortcut at the bottom).

## Apps

- **Pendant**: pendant mode with the last setup.
- **Gallery**: round previews of the media on the card.
- **Upload**: QR code, address and PIN of the upload page (the server only runs while it is open).
- **Dice**: tabletop dice for D&D, see below.
- **Clock**: time from the internet (NTP), kept by the RTC.
- **Settings**: Wi-Fi, screen (brightness, rotation 0/90/180/270 for how the board sits in the
  case, accent colour, auto off), pendant, night, updates, sounds, language (Italian / English),
  time zone, system (info, hardware: speaker and GPS, restart, power off, reset).
- **Info**: battery, power, microSD, network, firmware, memory, last restart, bug report. The
  last restart says why (power on, switched off by battery / button / menu, crash, hang, voltage
  drop) and, after a crash or a hang, which screen was open. A tap on it (or on **Report a
  problem**) opens the **bug report** page on the phone, always through the pendant's own
  hotspot (it works wherever the phone is, and when the Wi-Fi itself is the problem): the QR
  code joins the hotspot and the page opens by itself, showing everything as text with Copy
  all, Share (as a file) and Save file; then go back to your usual Wi-Fi to send it:
  - version and build, uptime and why the last start happened;
  - the record of the last restart: the screens before, uptime, the last input, the backtraces
    of both cores (16 and 6 return addresses), the exception registers, the crashed task's TCB
    and stack, free memory and the smallest free stack of the main tasks;
  - the state now: memory, every task with its smallest free stack, battery, microSD, Wi-Fi,
    GPS, speaker, update partitions, main settings;
  - the **log lines** of this run and of the run before (48 KB kept in a part of the PSRAM that
    survives a restart), so a crash report shows what led to it;
  - the reports saved after earlier crashes: after a crash, a hang, a watchdog or a voltage
    drop the next start writes the record and the log to the microSD (`/amulet/.diag`, the
    last 10).

  The PIN is added for phones on the hotspot; a page opened another way asks for it. Crash
  addresses are decoded with the `amulet.elf` of the release:
  `xtensa-esp32s3-elf-addr2line -pfiaCe amulet.elf <addresses>`. A stuck interface (no LVGL
  loop for 45 s) restarts the pendant instead of leaving it frozen.
- **Calendar**: three concentric rings, see below.
- **Tarot**: 78 round cards in a neon style, see below.
- **Trail** (-G board): record a walk and go back along it, save places and walk to them, see below.
- **Timer**: countdown timers and a pomodoro that ring on the speaker, see below.
- **Morse**: learn to hear and send Morse code, with the screen as the key, see below.

## Calendar

<p>
<img src="docs/img/calendar.png" width="180" alt="Calendar">
<img src="docs/img/calendar_day.png" width="180" alt="Calendar, the day page">
</p>

Days on the outer ring, months in the middle, years inside; the chosen values line up in the
window at 12 o'clock and the date is in the middle. Offline, no account.

- **Bezel**: turns the active ring. Past the end of a month the months ring turns too, past the
  end of a year the years ring.
- **Swipe** down (or left): the active ring moves inwards, days → months → years → days; up (or
  right) goes back out. The dots under the date show it.
  A tap on a ring makes it active.
- **Tap in the middle**: the day page (working day or holiday, days from today, the next holiday,
  ISO week, day of the year); the bezel moves it by one day, a tap goes back.
- **Long press**: back to today. **BOOT** leaves.
- Holidays are the Italian national non-working days (including Easter Monday and, from 2026,
  4 October), shown in the accent colour without names; Sundays are tinted.

## Tarot

<p>
<img src="docs/img/tarot.png" width="180" alt="A tarot card">
<img src="docs/img/tarot_spread.png" width="180" alt="Three-card spread">
</p>

The 22 major and 56 minor arcana, drawn for the round screen in a neon style (glowing lines on
pure black: the AMOLED lights only the lines). The cards live on the microSD: the first time the
app opens it offers to download them (about 3 MB, Wi-Fi needed).

- **Tap or shake** the deck: draw one card, or three (past, present, future): **swipe up/down**
  on the deck switches. Cards may come out reversed; **long press** on the deck turns that on/off.
- **Tap a card**: its meaning (upright and reversed, the drawn side first). A reversed card is
  shown upside down, with an upright *reversed* label. **Swipe right** or **long press**: back.
- **Spread**: reversed cards are marked under their position; tap outside the cards for the
  **reading**: past, present and future with each card, its orientation and the meaning of the
  side that came out. **BOOT** leaves.
- The names with a church background are secular here: II The Seer, V The Teacher, XV The
  Chains, XX The Awakening.

## Trail (GPS, -G board)

No maps: the pendant takes you back the way you came, or to a place you saved, as the crow
flies. Black screen, a thin line and a dot on the rim, so the AMOLED stays mostly off.

- **Record a trail**: the GPS keeps a point every 30 s (only when the pendant has moved 8 m),
  also with the app closed and the screen off; a walking figure next to the clock says it is
  recording. The trail is saved on the microSD as it grows (`/amulet/trail/track.txt`), so a
  restart keeps it: **Continue the trail** goes on, **New trail** starts over. The recording
  page shows the trail, its length, the points and the time; the button at the bottom stops it
  and then becomes **Retrace your steps**.
- **Go back** (Retrace your steps): the walked line around the pendant, scaled so the next point
  back is about halfway to the rim, and a dot on the rim that points to it. A point counts as
  reached within 20 m, and a shortcut to an older point skips ahead. The big number is the
  distance left to the start.
- **Save this place** (a parked car...): waits for a good fix, then asks for a name (keyboard;
  empty: "Place N"). A saved place shows its distance in the menu; a tap opens a compass: the
  rose turns with you and a needle points to the place as the crow flies, with the distance in
  the middle (arrived within 15 m). **Manage saved** renames or deletes a place
  and deletes the trail. Places live in `/amulet/trail/places.txt`.
- **GPS details**: coordinates, speed, direction and whether it is calibrated, satellites,
  accuracy, altitude, UTC time, messages, the I2C link, and a QR code with the diagnostics.
- **Direction without a compass**: the board has no magnetometer. While walking the GPS course
  gives the direction (after a few steps); in between, the gyroscope's turn rate around the
  vertical (taken from gravity, so it works hanging or flat) keeps it. Every GPS course while
  walking straight corrects the gyroscope drift, standing still the drift is learned from the
  gyroscope alone. Until the direction is known the view is north up and a line asks to walk a
  few steps with the screen facing forward; the dot on the rim is grey while it has drifted.
- The GPS is on only while it is needed (recording, guiding, saving, details); the Wi-Fi rests
  meanwhile (its radio, millimetres away, would drown the satellites). Without a valid clock the
  GPS time sets it, and the RTC.

The vector maps of earlier versions (`/amulet/maps`) are deleted from the card at start-up.

## Timer

Countdown timers that ring on the speaker (no alarms and no stopwatch: the pendant may be off
at a given hour, and its clock is not precise enough for a stopwatch).

- The app is a gallery, one page per timer: turn the bezel or swipe up and down to move. The
  ring along the edge shows the time left. After the timers come **New timer**, **Pomodoro** and
  **Ringtone and volume**.
- **New timer**: turn the bezel to set the time (10 s steps under a minute, up to 15 min steps
  over two hours, at most 24 h) and tap to start. Hold instead of tapping to give it a name.
- Tap a timer to pause or resume it. Hold it for its options: pause, one more minute, start
  over, stop, rename, keep in the list, delete.
- A timer with a **name** stays in the list after it rang (and after a restart): tap it to start
  it again. Timers without a name go away once they rang.
- **Pomodoro**: 25 minutes of work, then a 5 minute break, a 15 minute break every fourth
  session (the lengths are in the sound settings). Answering the ring starts the next phase.
- When a timer ends the screen lights up, even from the pendant mode or locked, and the ringtone
  plays for a minute (30 s to 5 min). Tap to stop it, or the round + on the left for one more minute;
  PWR or the bezel only silence it. The next timer to end is shown next to the clock at the top.
- **Settings › Sounds** (also the last page of the app): volume (0 to 10), ringtone (Chime,
  Music box, Beep, Birds, Zen, Rising: each change plays it), ring length, pomodoro lengths.

The timers count on the chip's clock, which keeps going in light sleep, so they do not need the
time of day. They are checked by the interface every 200 ms (once a second with the screen
locked); the speaker amplifier and the codec clocks are on only while a sound plays.

## Morse

A Morse trainer (from the author's earlier Gadget firmware), played on the speaker. Everything
is done by touch: the buttons are only for going back.

- **Listen** (Koch method): a letter plays, tap the right one among up to four. Tap anywhere
  else to hear it again. It starts with K and M; at 90 % over the last 20 answers a new letter
  opens (it plays three times), up to 40 (letters, digits, punctuation). New letters and the
  ones you miss come up more often, never the same one twice in a row. A right answer moves on
  by itself; a wrong one plays again with the answer in sight.
- **Send**: key the letter shown with your finger anywhere on the screen (short = dot, long =
  dash). It hears your speed, tells you what you sent and moves on. Swipe up for another letter.
- **Free key**: key anything, it is decoded as you go and your speed is shown. Swipe up clears.
- **Text**: type a text, it plays in Morse with the letter and its signs shown while playing.
- **Table**: every character with its signs; tap to hear it.
- **Settings**: speed (5-35 words per minute), effective speed (Farnsworth spacing: fast
  letters with longer gaps, the recommended way to learn), tone (400-1200 Hz), start the course
  over. The volume is the one of Settings › Sounds.

Swipe right or BOOT goes back. While the key is open the finger counts as lifted after ~35 ms
instead of ~70 ms, so short dots are not stretched.

## App files on the microSD (asset packs)

Images and texts of the apps are not in the firmware: each app has a pack (`tools/packs/<name>.py`
draws it, `tools/packs/build.py` turns it into `<name>.amp`) attached to every release. The first
time an app needs it, the pendant downloads it into `/amulet/apps/<name>/` and writes a
`.version` file last; an app asks for the pack version it was written for, so a changed pack is
downloaded again. Format: `main/core.h`.

## Dice

<p>
<img src="docs/img/dice.png" width="200" alt="Dice">
<img src="docs/img/dice_stats.png" width="200" alt="Ability scores">
</p>

| Gesture | Action |
|---|---|
| Tap / shake the pendant | roll (the die rattles, then lands) |
| Swipe right / left, or tap a die on the lower edge | next / previous die: d4, d6, d8, d10, d12, d20, d100 |
| Bezel | more / fewer dice (1 to 20); in Daggerheart the modifier |
| Swipe up / down | roll mode: normal, advantage, disadvantage (d20: roll twice, keep the higher / lower), Daggerheart, Daggerheart +d6, Daggerheart -d6 |
| Long press, or three quick taps | options |
| Tap the last results (left edge) | history |
| BOOT | back to the home screen (AmuletDice: the options) |

**Daggerheart**: the duality roll, two d12 for Hope (left, gold) and Fear (right, violet).
The total says *with Hope* or *with Fear* after the higher die; doubles are a **critical**.
Advantage adds a d6, disadvantage takes one away; the modifier counts too.

The battery sits on the top of the rim (red from 20 %, green while charging) and the last four
results on the left arc, newest at the top. The screen of the dice does not lock while you play:
it dims after 20 s without a touch and goes off after 5 minutes (options › *Dice screen off*:
2, 5, 10, 30 min or never), and a touch wakes it without PWR; after 10 minutes off it locks so
the touch controller can rest too. PWR still locks it at once.

A natural 20 turns gold, a natural 1 red. With several dice (or advantage) the single dice are
listed under the total, discarded ones in brackets; from 7 values on the die outline makes room
and they are shown in rows across the screen. Options: number of dice, modifier (−20 to
+30), roll mode, **saved rolls** (a list of up to 24 rolls with a name typed on the keyboard,
e.g. "Fireball" for 8d6: tap one to roll it, rename it, give it the current roll, move it up or
down, delete it), **ability scores** (4d6 drop the lowest, six times, with the D&D modifiers;
tap to roll again), **history** of the last 30 rolls (kept across restarts), **roll
statistics**, shake to roll on/off. The unnamed saved rolls of earlier versions move into the
list by themselves. Rolls use the ESP32's hardware random
generator without modulo bias.

**Roll statistics** count every die ever rolled (dropped ones too), per type, in the NVS. Each die
shows its mean against the expected one; a tap shows how often each face came up against the
expected line, with a chi-square verdict (fair / uneven / too few rolls, at least 5 per face).
**Luck** (0-100) is where all the rolls together sit on the normal curve: 50 is exactly average,
84 one standard deviation above. With a microSD, every roll is also appended to
`/amulet/dice/rolls.csv` (time, dice, values, total).

### AmuletDice: only the dice

A second firmware built from the same code (`-DAMULET_DICE=1`, project `amuletdice`): the dice
screen is the first and only one, with everything above. AmuletDice skips the media scan, the
timers and the GPS probe, and keeps the Wi-Fi asleep while the dice are on screen.

| Button / gesture | Action |
|---|---|
| PWR tap | lock / unlock the screen |
| PWR held 8 s | power off (the ring fills up, then the goodbye screen) |
| BOOT, long press or three quick taps | options (saved rolls, history, statistics… and **Settings**: screen, battery, language, Wi-Fi, updates, system) |
| BOOT held | back to the dice from any menu |

On its first start (also over an AmuletOS installation) the battery guard is set to **20 %**: under
it, without a charger, the pendant warns and switches off after 30 s (Settings › Battery). OTA
updates come from `amulet-dice-app.bin` of the same release; AmuletOS and AmuletDice never
update into each other (different project names), the web installer switches between them and
the settings stay.

## Battery

Made for a small cell (default 500 mAh, set the real capacity in Settings › Battery):

- **Charger** at about 0.5 C for the set capacity; *Charge to 90 %* stops at 4.1 V instead of
  4.2 V, kinder to the cell.
- **Protection**: warnings at 15 % and 7 %. Under the *Power off below* threshold (3 % by
  default, up to 50 %, or never) and without a charger, a screen says the pendant switches off
  in 30 s to protect the battery; its button opens the setting. Plugging in the charger or
  lowering the threshold calls it off. The PMU also cuts the power below 3.2 V on its own.
- **Power saving** (on by default): the CPU runs at 80 MHz and goes into light sleep whenever
  nothing is happening, 240 MHz only while drawing or decoding. The AMOLED keeps a still picture
  on its own, so a photo in pendant mode costs little more than the screen. With the screen off
  the panel sleeps too. Off on USB power (the serial link would drop) and when the setting is off.
- **Wi-Fi only when needed** (on by default): the home connection pauses in pendant mode and
  after a minute with the screen off; it comes back by itself in the menus.
- Inputs are polled less often when only the buttons matter (pendant mode, screen off).
- **Pendant mode with the screen off** (PWR): the player stops reading and decoding until the
  screen is back; locked, the IMU rests and the housekeeping timer runs once a second. With the
  screen on, animations use full speed only to decode each frame.
- **Percentage**: from the PMU fuel gauge. A gauge that has not learned the battery yet (a new
  cell) can be far off, so then the percentage comes from the voltage and shows a `~` (e.g.
  `~78%`) until the two agree. Changing the capacity in the settings, or plugging a battery in
  while on USB, restarts the gauge for the new cell.
- **Clock always on** (Settings › Screen, on by default): the clock app keeps the screen on, mostly
  black so it costs little; untouched it dims, stops the seconds ring and pauses the Wi-Fi. The
  digits move a few pixels every minute so they do not burn into the panel. Touch only brings
  it back to full brightness (no swipe back): BOOT leaves the clock.

What uses most is the screen itself (brightness and how much of the picture is lit: black is
free on an AMOLED) and animations, which decode JPEG frames all the time.

## Media formats

The phone does the heavy work, the pendant only stores and plays files:

| On the phone | On the card (`/amulet`) |
|---|---|
| Photo (JPEG, PNG, HEIC...) | `name.jpg`, 466×466, cropped to the circle |
| GIF | `name.amj`, every frame as a JPEG with its own delay |
| Video (MP4, MOV, WebM...) | `name.amj`, 10-24 fps, up to 60 s, no audio |

Plus a 240×240 preview in `/amulet/.thumb/`. **AMJ** ("Amulet Motion JPEG") is a tiny container:
a 16-byte header (`AMJ1`, width, height, frame count), an index of `{offset, size, delay_ms}` per
frame and the JPEG frames (see `main/core.h`). Frames are decoded with Espressif's SIMD JPEG
decoder (`esp_new_jpeg`) and sent straight to the panel; the target is 15-20 fps at full
screen (not measured on the board yet).

Files can also be copied onto the card by hand (`.jpg` at 466×466, `.amj`): the gallery makes
the preview itself when there is none.

## Build

ESP-IDF **5.4.2**, target `esp32s3`.

```bash
sh tools/fetch_deps.sh      # LVGL 9.2.2 and esp_new_jpeg into components/ (not kept in git)
```

```bash
idf.py set-target esp32s3 && idf.py build
```

```bash
idf.py -p /dev/ttyACM0 flash monitor
```

AmuletDice, in its own build folder:

```bash
idf.py -B build-dice -DAMULET_DICE=1 -DSDKCONFIG=build-dice/sdkconfig set-target esp32s3
```

```bash
idf.py -B build-dice -DAMULET_DICE=1 -DSDKCONFIG=build-dice/sdkconfig build
```

Flashing from `idf.py` writes the partition table and the app; the settings (NVS at the end of
the flash) stay.

### Tests, simulator, mock device

```bash
make -C tests               # native tests of the pure logic (main/core.c)
```

```bash
sh tools/sim/run.sh         # the real screens on the PC: tools/sim/out/*.png + layout-report.md
```

```bash
python3 tools/mock_device.py   # the upload page on http://localhost:8466 (PIN 1234), no board needed
```

The simulator compiles LVGL and the real UI code with fake hardware (`tools/sim/stubs.c`) and
checks that no text leaves the circle. It needs one `idf.py build` first (for the LVGL
configuration) and Python with Pillow.

## Project layout

| Path | What |
|---|---|
| `main/board.*` | I2C chips: PMU, IO expander (PWR button), RTC, IMU, touch reset |
| `main/display.*` | CO5300 over QSPI, LVGL task, rotation, direct frames for the player |
| `main/input.*` | touch gestures (swipes, taps, long press, bezel, pull-down) and buttons |
| `main/ui.*`, `main/menu.c` | screen stack, overlays, power/lock, the round menu |
| `main/apps/` | home, gallery, pendant (player), upload, clock, settings, Wi-Fi, keyboard, OTA, quick panel, info |
| `main/media.*`, `main/core.*` | media library, JPEG decoding, AMJ format (pure logic in `core.c`, tested) |
| `main/web.*`, `main/www/` | web server and the upload / Wi-Fi pages served by the pendant |
| `main/wifi_mgr.*`, `main/ota.*` | Wi-Fi, hotspot with captive DNS, NTP; updates from GitHub |
| `main/audio.*`, `main/timers.*` | speaker (ES8311, I2S, a small synthesiser for the ringtones), the timers |
| `main/i18n.*` | texts in Italian and English |
| `web/` | web installer (GitHub Pages) |
| `tools/` | fonts, dependencies, simulator, mock device, asset packs (`tools/packs/`) |

## Roadmap

- GPS app for the -G variant (position, speed, compass)
- More apps in the launcher, watch faces as pendant content
- Lower power in pendant mode (light sleep between frames of still images)

## Credits

- Board support, display and touch sequences, Wi-Fi and OTA logic adapted from
  [raxp122/ESP32-Developement](https://github.com/raxp122/ESP32-Developement).
- [LVGL](https://lvgl.io) (MIT), [esp_new_jpeg](https://github.com/espressif/esp-adf-libs/tree/master/esp_new_jpeg)
  (Espressif MIT), [Poppins](https://fonts.google.com/specimen/Poppins) (SIL OFL, `tools/fonts/OFL.txt`),
  Font Awesome 5 Free icons shipped with LVGL, [ESP Web Tools](https://esphome.github.io/esp-web-tools/).

License: MIT (see `LICENSE`).
