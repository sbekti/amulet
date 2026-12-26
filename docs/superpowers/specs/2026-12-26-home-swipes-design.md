# Swipes on Home: design

A swipe left or right on Home opens an app, or one of the charm's own screens, that the owner chose for that side.

## Goals

- The one or two apps used most are one swipe away.
- The owner chooses, where the apps already are. Without a choice nothing changes.

**Left out:** pages to swipe through, live information on Home, a second place to choose in Settings.

## What similar devices do

| Device | Taken from it |
|---|---|
| [Wear OS](https://developer.android.com/training/wearables/design/tiles) | A swipe left from the watch face shows what the owner picked for it |
| [Garmin](https://www8.garmin.com/manuals-apac/webhelp/forerunner570/EN-SG/GUID-F151A42A-F8F4-497E-9705-45238D121E27-3229.html) | Hold an entry to change it |

## Choosing

Hold an app, Activity, App Store or Settings in the apps grid. Its options have two switches, **Home Swipe Left** and **Home Swipe Right**.

- A side opens one thing: turning it on takes the side from what had it. One app may have both.
- An app that is removed gives up its sides. A new owner starts without any.
- A guest can use the swipes. The switches say "Not Available" and stay as they were.

## The swipe

- 80 px, at least twice as far across as up or down, from anywhere on Home. That is Quick Settings' swipe back.
- As for the other swipes on Home: not while locked, asleep, asking something, in a voice turn or in a call. A swipe that starts on a control
  doesn't press it, and holding still talks to Muse.
- What opens comes in from the side the finger pulls it from. Going back, a swipe right, leads Home, also from the App Store, whose way back
  is the grid when it was opened there.

## Approaches

| Choosing | Trade-off |
|---|---|
| **In the options of a held app (chosen)** | That screen knows the app, and Move and Remove are there. Nothing says that it exists |
| A page in Settings with a list of apps | Easier to find, but Settings doesn't know the installed apps |

| Opening | Trade-off |
|---|---|
| **One app a side (chosen)** | One gesture, and the grid still has the rest |
| A row of favorites to page through | Holds more, but takes a swipe and a tap, as the grid does |
| Pages with live information | Most useful at a glance, but only one app runs at a time |

## Limits

2 KB of flash, no RAM. The two choices are read from flash as a swipe ends.
