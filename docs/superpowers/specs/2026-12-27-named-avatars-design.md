# Named pixel avatars

A renderer can provide a list of unique names and select a character by index.
Keep the names and art in the renderer. The public build has no list and shows no picker.

Settings > Display > Avatar shows the active name. Tap it for a scrolling list of
[radio buttons](https://developer.android.com/reference/kotlin/androidx/wear/compose/material3/RadioButton.composable).
One tap selects a character immediately. Back returns to Display, Home shows the
character and Talk keeps its usual voice action.

Save the name so reordering the list preserves the selection. If the name disappears,
use the first character. On upgrade, map the original switch to the first character
for Jolly or the second for Custom. Keep names within 31 UTF-8 bytes.

Keep at least 512 KiB free in the update slot. Share the pixel buffers across
characters. Only the open list needs a widget per choice.
