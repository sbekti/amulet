# Music: design

An MP3 player on the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm for songs on its microSD card.

## Goals

- Play MP3s from a FAT32 card, and keep playing on Home, in other screens and with the screen asleep.
- Follow Wear OS's media screens, with the charm's own look and wording.
- Use as little RAM as possible, and almost none while closed. Flash and RAM are reserved for Tailscale.

## Approaches

The charm stops an app when it is left, so a player that is only an app would go silent on Home. The firmware holds the part
that reads the card and plays.

| Approach | Trade-off |
|---|---|
| **Installable screens + small firmware player (chosen)** | The App Store installs, updates and removes the screens. Avoids `muse_settings_ui.c` and `muse_apps_launcher.c`. |
| Everything in the firmware, like Activity | Also works, but edits about eight places in those two files, and every charm carries the screens. |
| Everything in the app | Least firmware, but music stops when you leave, and apps can't read the card or play audio files. |

The App Store publishes the app as it does any folder in `apps/`.

## Screens

```
   1. Folder                2. Player

      Albums               Song Title →
 ( ▶ Song Title    )         Artist
 ( 📁 First Album  )     ━━━━━━●─────────
 ( 📁 Second Album )     1:18        3:45
 ( Loose Song      )     ( ⏮ )  ( ⏸ )  ( ⏭ )
                         ( 🔀 )  ( 🔊 )  ( 🔁 )
```

- **Folder** is a scrolling list under the folder's name: its folders by name, each with a folder icon, then its songs. It opens on the card's
  main folder. Rows are 44 dp high and touchable over 48 dp, so four are in view. The current song has the charm's "on" colour and a
  play icon. Names take up to two lines, since many files are named "Artist - Title". Tapping a song plays it and opens
  the player. Tapping the current song only opens the player.
  While a song of another folder plays, it is the first row, so the player is always one tap away. File names are shown, not
  tags: they keep an album in order, and reading tags would open every file.
- **Player** never scrolls and shows every control at once. Play/Pause is 72 dp, the other buttons 48 dp. Long titles
  scroll sideways. KEY3 also plays and pauses.
- **Title and artist** come from the file's ID3 tag, also on Home. Without a tag the title is the file's name, and without an artist its line
  says "3 of 24".
- **Cover:** the picture in the file, or else `cover.jpg` or `folder.jpg` beside it, fills the screen behind the controls. It is darkened to
  30%, so that the secondary text keeps [4.5:1](https://www.w3.org/WAI/WCAG22/Understanding/contrast-minimum.html) on a white one (5:1). It appears once read,
  without a fade, because each full redraw takes too long, and the one before stays until then. Without a cover the screen is black. Wear OS's guidance says nothing about artwork here.
- **Seek bar:** a thin slider with a round handle. Drag it, or tap anywhere on it, and the song jumps on
  letting go. Its touch area is taller than the bar looks, and a drag along it never counts as the swipe back.
  The time played is under its left end and the song's length under its right, as in Media3 and most players. During a
  drag the left one shows where the finger is.
- **Volume** opens the charm's own volume card, the one Speaker opens on Home. It closes 3 s after the last touch.
- **Shuffle** plays the song's folder in a new order with that song first, so each of the others follows once. Off puts the folder back in
  order, from that song on.
- **Repeat** goes from off to the folder to the song (a "1" in the icon). With the folder, Previous and Next go around its ends. Both buttons
  have a circle while they're on.
- **Resume:** Music opens on the last song, paused where it was, with its shuffle and repeat, also after a restart. If the card no longer
  has it, Music opens on the main folder.
- **Visualizer:** swipe left from the player for an analyser like Winamp's, still under the title and artist: 19 bars from low notes to high, in
  segments, each with a peak that waits and then falls. Swipe right or the left button goes back. Two dots at the foot show the page. It moves
  20 times a second, and stops in a pause, with the screen asleep and on any other page. It doesn't keep the screen on.
- **Home** shows the playing song in the pill a running timer uses, and a tap there opens Music. A long name scrolls while
  Home is in view. Beside a timer there is only room for the note icon. The pill goes when the music pauses or stops.
- **Moving around:** Music opens on the player if there is a song, otherwise on the main folder. Swipe right, or
  the left button, goes from Player to the folder, then up a folder at a time, then to Apps. The list opens at the current song, or
  at the folder just left.

| Wear OS guidance | Here |
|---|---|
| [Up to five player buttons](https://developer.android.com/design/ui/wear/guides/patterns/media), in a [header, middle and footer](https://developer.android.com/design/ui/wear/guides/m2-5/surfaces/media-apps) | Six: Previous, Play/Pause, Next, and a footer of three, the most it takes on screens over 225 dp: Shuffle, Volume, Repeat |
| [Play/Pause 72 dp on screens over 225 dp; footer targets at least 48 dp](https://developer.android.com/design/ui/wear/guides/m2-5/surfaces/media-apps) | The charm counts as 240 dp, so 72 and 48 |
| [A volume button opens a volume screen; long titles scroll](https://developer.android.com/design/ui/wear/guides/m2-5/surfaces/media-apps) | The charm's volume card; titles scroll |
| [Progress frames the play button](https://developer.android.com/design/ui/gallery/media/jetcaster) | A straight bar instead, because a ring around a button is hard to drag accurately |
| [Few levels of navigation](https://developer.android.com/design/ui/wear/guides/patterns/media) | As many as the card has folders, as MP3 players had. The path takes 255 bytes |
| Wear Compose skill: header plus full-width buttons for lists; fixed layout for media controls; theme colours and text sizes | Same, through `charm.h` and `charm_colors.h` |

Google's readable text doesn't cover exact button positions, how to mark the current song, swipe order, or empty and error
screens. Those follow the charm's own screens.

| Situation | Text | Button |
|---|---|---|
| Reading the card | Reading your card... | none |
| No card, or unreadable | Your charm can't read a card. Insert a microSD card formatted as FAT32. | Try Again |
| An empty card | There are no songs yet. Add MP3 files or folders to the card. | Try Again |
| An empty folder | No songs here | none |
| Card removed while playing | As for no card | Try Again |
| A cover the chip can't decode: progressive JPEG, PNG | As without a cover | none |
| A song is damaged, or isn't an MP3 | It is skipped after 128 KB without sound | none |
| Over 100 folders and songs in a folder | "First 100 of 130" under the header | none |

**Behaviour:** songs follow on by themselves and stop after the last one of their folder, unless it repeats. A folder or song without any sound isn't repeated. Browsing never stops a song. Previous and Next are disabled at the ends. Music
pauses while Muse listens, speaks or is in a call, and while a timer rings, then continues. Tap Sound is silent over music. Speaker off and Flip to Mute silence it, as they do
other sounds.

**Left out:** other formats, a dim always-on player, and formatting cards.

## Design

**Player: new `esp32/components/muse/muse_music.c` and `.h`**, behind `CONFIG_MUSE_MUSIC` (this board only, off by default)

- Lists up to 100 folders and `*.mp3` files of one folder, sorted by name, skipping hidden ones and names that start with `.`. The folder
  that plays and the one shown are kept apart, each as a path and one byte an entry.
- One task reads the file, decodes it with the existing `minimp3`, mixes to mono and fills a small ring buffer.
  Songs at 32, 44.1 and 48 kHz play as they are. Lower rates are raised two or four times by interpolation, because the
  microphone codec, on the same bus, has no clock settings for them. The next song starts once the last one has played.
- **Length** comes from the "Xing" or "Info" header most encoders write into the first frame, or else from the file's size
  and bitrate. **Progress** counts what was decoded since the last seek, so the time runs evenly in any file.
- **Seeking** goes to that share of the file, by the header's table where the bitrate varies, and resets the decoder,
  which finds the next frame by itself. Without a table the place is approximate in such a file. A jump drops the sound
  still waiting to play. Embedded artwork at the start is skipped.
- **Tags** (`muse_music_tag.c`): ID3v2.2 to 2.4, unsynchronised ones too, and ID3v1. Read once as a song opens, in under 1 KB of stack.
- **Cover** (`muse_music_cover.c`): the ROM's JPEG decoder shrinks the picture as it decodes, straight from the card, so neither the file nor
  the whole picture is ever in memory. Blocks are averaged into a 240 px square, darkened, and dithered, because RGB565 has few dark levels.
  It runs on the thread that loads images for apps, below the player's priority, with the card under FatFs's own lock. It gives up as soon as
  the song changes or the player closes.
- **Order:** the folder's songs are kept by name and as they play, one byte each. A shuffled folder that repeats keeps its order.
- **The last song** is one NVS value (`muse_music`, up to about 0.5 KB): its path, place, length, shuffle and repeat. It is written only on a
  pause, on leaving Music and when playing ends, and only if it changed, to spare the flash. The length is there because a paused song isn't
  decoded. A factory reset erases it with everything else of the owner.
- **Visualizer** (`muse_music_bars.c`): a 1,024-point FFT, done on the app's thread when it asks, in 4 KB held only for that moment. It takes the
  sound that plays 1/32 s later, about when the bars are on screen. The bars show what people hear, which is linear in neither pitch nor level:
  - Each bar has two of the ear's own filters, on the [ERB scale](https://ccrma.stanford.edu/~jos/bbt/Equivalent_Rectangular_Bandwidth.html), and all the
    energy in them.
  - Notes count as in [ITU-R BS.1770](https://www.itu.int/rec/R-REC-BS.1770)'s K-weighting, by which the loudness of music is measured, plus 1.5 dB an octave, so
    that average music comes out level. [cava](https://github.com/karlstav/cava) evens it out about as much.
  - Height is loudness by [Stevens's law](https://en.wikipedia.org/wiki/Sone): 10 dB more is twice as high. The app scales it to the loudest of late, so quiet
    songs fill the screen too.
- **Drawing it:** six charts on top of each other, one area to redraw; a widget for each bar would make LVGL redraw the whole screen. Each shape
  costs time as well, so bars that wouldn't show are left out.
- The disk registered with FatFs is read-only, so the firmware has no way to write to or format a card.

**Speaker: a few lines in `muse_voice.c`, and the rate in `muse_audio.c`**

- When `voice_task` is idle and music is waiting, it writes a piece of music instead of reading the microphone.
- The speaker and microphones share one clock. `muse_audio_write_at()` reopens the codecs at the song's rate, and the
  next microphone read or other sound reopens them at 16 kHz. That takes about 0.1 s, mostly the wait that keeps the amp
  from popping.
- Muse's turns, replies and calls already take over that task, so music pauses and resumes without new coordination.
- Music counts as a reason not to rest, so it plays with the screen asleep on battery. It gives way to phone audio through
  the existing `client_playing()`.

**Link to the app: the existing device interface, so the app API doesn't change**

- A `music` device, registered in `board_capabilities.c` beside `speaker`. Readings: `playing`, `song`, `songs`,
  `progress`, `length`, `here` (the song's number in the shown folder), `shuffle` and `repeat`. Actions: `play` (a song of the shown folder), `pause`, `seek`,
  `volume`, `open` (a folder, or the one above) `skip` (within the song's folder), `shuffle` and `repeat`. Event: `changed`.
- Devices return only numbers, so `file_read("/music/folder")` returns the shown folder and `file_read("/music/song")` the song's title and artist.
  `ui_image_load(image, "/music/cover")` shows its cover, and `file_read("/music/bars")` returns the visualizer's bars. That is a few lines in
  `muse_apps_files.c` and `muse_apps_ui.c`, allowed only for apps that name the `music` device. `file_read("/music")` still gives an app from before folders the
  main folder's songs. The app needs API 1.9, so the App Store offers it only to firmware with folders.

**App: new `apps/music/music.c`**

- The manifest requires `music` and has the `description` the App Store needs.
- `sdk/charm.h` gains a list, its rows (a button with its text, like the charm's own, and room for an icon), a seek bar, a toggle, page dots and icon names, for any later app to reuse.
- `muse_font_charm_icons_480.c` gains `skip_previous`, `music_note`, `folder`, `shuffle` and `repeat`.

**Settings: `sdkconfig.amulet`** turns on `CONFIG_MUSE_MUSIC`, UTF-8 file names, and turns off ESP-IDF's SDIO support. Accented letters show as
plain ones, as elsewhere on the charm. Scripts its font lacks show as boxes.

## Memory

**Nothing is held while Music is closed and silent**, apart from a few bytes of state. While playing:

| In PSRAM | Size | How it's kept small |
|---|---:|---|
| Task stack | 20 KB | 16.3 KB is the decoder's own scratch. The measured peak is 17.3 KB |
| Decoder state | 6.7 KB | Fixed by `minimp3` |
| Sound waiting to play | 16 KB | 170 ms at 48 kHz. Reduced if the card's measured delays allow |
| One decoded frame | 4.6 KB | Mixed straight into the ring, with no second buffer |
| File being read | 4 KB | Just over two of the largest frames |
| Card and file system | about 2 KB | 512-byte sectors, one open file |
| Song order | 0.3 KB | One byte a song, three times. Names are read from the card again when needed |
| **Total** | **about 53 KB** | One block for all the buffers, so nothing fragments |

| Other memory | Size | How it's kept small |
|---|---:|---|
| Internal RAM while the card is in use | about 2 KB | One 512-byte transfer at a time, stack in PSRAM, bus released afterwards |
| Song names | about 3 KB | Held only while Music is open |
| The open app | about 100 to 130 KB | One screen exists at a time. Each song is a button and a label with shared styles. Pomodoro peaks at 108 KB, mostly fixed cost |

**Code.** Code also takes PSRAM on this charm, in 64 KB pages, so the card is read with ESP-IDF's SPI driver and FatFs
directly. Its SDMMC driver and file layer would add about 27 KB, and SDIO support 4 KB.

Measured by building all four profiles before and after:

| | Release | Bench | Release + Tailscale | Bench + Tailscale |
|---|---:|---:|---:|---:|
| Code | +25,132 B | +29,616 B | +25,028 B | +29,336 B |
| Constants and an icon | +3,760 B | +9,328 B | +3,696 B | +9,200 B |
| Signed image, padded to 64 KB | +64 KB | +64 KB | +64 KB | 0 |
| PSRAM reserved for code, in 64 KB pages | +64 KB | +64 KB | 0 | 0 |

Static internal RAM grows by about 0.2 KB (0.5 KB on the bench), static PSRAM not at all.

Release builds leave out the card driver's own log messages, which were 9 KB. The player's log still says whether no card
answered or it isn't FAT32.

The app is an 8 KB file in the charm's app storage.

On the charm, a song playing with the app closed takes 53 KB of PSRAM and about 2 KB of internal RAM, and the open app
113 to 115 KB of PSRAM. The task's stack peaks at 17.3 KB of its 20 KB. Fifteen rounds of opening, playing, pausing and
closing gave back everything.

An app used to need 1 MB of free PSRAM beside the 1 MB kept for the rest of the charm. With Tailscale and a song that left
none could open, though the largest here peaks at 115 KB. Now an app needs 512 KB beside the same reserve.

**Left alone**, because each risks bugs for a small gain:

- Borrowing Muse's own decoder and buffers saves about 15 KB, but a late reply could corrupt the song or the reply.
- Writing a FAT32 reader saves a few KB of code, but gives up a proven one.
- Decoding on the voice task saves a stack, but a slow card could then stall Muse.

## Verification

- **Host test**, `esp32/tests/test_music.py`: listing, sorting, hidden files and the 100-song limit; shuffle, repeat and resume; tones in the visualizer's bars; decoding the existing
  `test_reply.mp3` to the right length; every MP3 rate; seeking to the start, middle and end; skipping artwork; a damaged file and a read error.
- **Existing tests** for the files touched: voice notes, app files and app devices.
- **On the charm**, new `tools/amulet/hil/test_music.py`: play, go Home, confirm it still plays, reopen on the player,
  seek, pause. It skips when there's no card.
- **Memory:** the task's lowest free stack, the card's longest delay, and free PSRAM and internal RAM before, during and after
  20 rounds of opening, playing and closing. Repeated rounds write nothing to flash.
- **By hand:** 30 minutes of playback without gaps while Wi-Fi is busy; talk to Muse mid-song; screen asleep; Speaker off;
  a Pomodoro chime during a song; pull the card mid-song, then Try Again; scroll 100 songs smoothly; memory returns to its
  starting level after closing.

## Limits

- The sound is mono: the charm has one speaker.
- The speaker holds 11 ms of audio at 44.1 kHz, so a slow moment in the voice task can be heard as a gap.
- Pressing to talk during a song starts the microphone about 0.1 s later than usual, and without the usual pre-roll.
