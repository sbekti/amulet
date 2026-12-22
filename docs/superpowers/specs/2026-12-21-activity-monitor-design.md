# Activity Monitor: design

A screen on the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm that shows how busy the processor is and how much memory is
left. Until now that needed a computer and `amulet mem`.

## Goals

- Show CPU, memory and storage at a glance on one screen, with details below.
- Look and behave like the charm's other screens.
- Cost almost nothing while closed. Flash and RAM are reserved for Tailscale.

## Non-goals

Background apps, stopping apps, CPU per task, graphs, and battery details, which are in Settings > Battery.

The charm runs one app at a time, so a list of running apps would always be empty here. The screen names the last app
used instead, with the most memory it took.

## Approaches

| Approach | Trade-off |
|---|---|
| **A page in the firmware, opened from the Apps menu (chosen)** | Reuses the Settings pages' list, rows, swipes, refresh and idle close. Takes a little firmware on every charm. |
| An installable WebAssembly app | No page code in the firmware, but it needs a new device to read from, and counts its own memory in the readings. |
| Its own screen beside the launcher | Repeats navigation, refresh and idle close. |

[Tactility](https://github.com/TactilityProject/Tactility), an ESP32 OS, shows "free of total" for internal and external
memory. [macOS Activity Monitor](https://support.apple.com/guide/activity-monitor/view-information-about-processes-actmntr1001/mac)
shows CPU and memory for each process.

## Screen

**Activity** in the Apps menu, after the installed apps, opens it. The full name doesn't fit beside that menu's icon.

Five meters, each a name, a value and Software Update's progress bar, then rows as in About.

| Item | Shows |
|---|---|
| CPU 1, CPU 2 | Share of each core's time spent busy since the last refresh; "-" until there are two readings |
| RAM, PSRAM | Used and total, such as "236 / 297 KB". The bar fills as memory is used |
| Storage | The apps' flash, used and total, such as "16 KB / 2.0 MB" |
| Temperature | The chip's: Normal, Warm from 65°C or Hot from 80°C, then the number |
| Wi-Fi | Good, Fair or Weak, as the status bar's three bars, then the signal in dBm; or Off, or Not connected |
| Last App | Its name and the most memory it took, or "None since restart" |
| Uptime | Time since restart |
| Lowest Free RAM | The least free since restart |
| Largest Free Block | The largest single piece of RAM that could be allocated |

- It refreshes every 2 seconds, and only while it shows.
- The totals are what the firmware can allocate, so they are less than the chip's 512 KB and 8 MB.
- A nearly full RAM bar is normal on this charm, so it has no warning colour.
- Swipe back returns to the Apps menu. The 30 s idle close works as in Settings.

## Readings

- **CPU:** ESP-IDF holds a power lock, `rtos0` or `rtos1`, while a core isn't idle, and `CONFIG_PM_PROFILING` counts how
  long. Release builds already have it for Settings > Battery, whose reader and buffers this uses. FreeRTOS run-time
  statistics would add to every task's control block and to every task switch.
- **Memory:** the heaps' free, total and lowest-free counters. The largest free block needs a walk through the heap with
  its lock held, so it's read for internal RAM only, never for PSRAM.
- **Storage:** the task that installs and removes apps measures it after each change. Measuring walks the file system and
  waits for an install to finish, so the screen never does it.
- **Temperature:** ESP-IDF's sensor driver, on only while the page is open. The thresholds are this design's own: the chip
  runs warmer than the room, and the words only say whether that's unusual.
- **Last app:** the app runtime hands its title and peak to the app view when an app stops.

## Cost

The Tailscale bench image against the same build without this feature:

| | Added |
|---|---:|
| Code | 3,704 B |
| Constants, including the icon | 1,840 B |
| Signed image, and PSRAM reserved for code, both in 64 KB pages | 0 |
| Internal RAM, always | 16 B |
| PSRAM, always | 168 B |
| PSRAM, while the page is open | 16 KB |

The first version, without storage, temperature and Wi-Fi, took 1.1 to 1.6 KB of code and 0.9 KB of constants in the
four profiles. Most of the rest is ESP-IDF's temperature sensor driver.

On the charm, one refresh took about 2 ms, or 0.1 % of a core. The CPU figures were within 2 points of FreeRTOS's
run-time statistics, measured before storage, temperature and Wi-Fi were added. Free memory returned to the same byte
after 20 rounds of opening and closing.

No new task, timer or build option.
