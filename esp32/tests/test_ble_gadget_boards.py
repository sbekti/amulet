# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Boards with Muse Gadgets BLE audio.

- The Muse apps pace a call's reply stream at a live depth of at most 100 ms,
  and a device whose listed floor is over that gets none and plays from its
  whole buffer (../protocols/mgcommands.h). The floor is the player's
  prebuffer and chunk plus the speaker's output depth: the board's I2S DMA
  (main/mg_glue.c speaker_depth_us, mg_play_live_floor_us). Every board a
  BLE gadget profile builds keeps it within the apps' depth.
- A talk press during a reply clears what the speaker's DMA holds
  (muse_audio_speaker_clear), which needs the board to hand its TX channel to
  muse_audio before enabling it.
- A crash loop ends in SAFE (the boot guard), and holding the SAFE key 5 s
  leaves it; on a talk-key-only board the same key opens setup mode, the only
  way to set it up again. Each board has that key (muse_board_t.safe_key).
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components" / "muse"
APPS_LIVE_DEPTH_US = 100_000   # ../protocols/mgcommands.h: "a depth of at most 100 ms"


def define(path: Path, name: str) -> int:
    m = re.search(rf"^#define {name} (\d+)", path.read_text(), re.M)
    assert m, f"{name} in {path.name}"
    return int(m.group(1))


BLE_BOARDS = (
    "board_waveshare_s3_175c.c",
    "board_waveshare_s3_216.c",
    "board_waveshare_c6_18.c",
    "board_sensecap_watcher.c",
    "board_m5stack_stopwatch.c",
    "board_waveshare_s3_rlcd42.c",
)


class BleGadgetBoardTest(unittest.TestCase):
    def test_every_ble_gadget_board_is_paced_at_the_apps_live_depth(self) -> None:
        dma_h = MUSE / "muse_audio_dma.h"
        play_h = ROOT / "components" / "muse_gadget_ble" / "mg_play.h"
        rate = define(MUSE / "muse_audio.h", "MUSE_AUDIO_RATE")
        player = define(play_h, "MG_PLAY_PREBUFFER_US") + define(play_h, "MG_PLAY_CHUNK_US")
        lookahead = define(MUSE / "muse_spk_dsp.h", "MUSE_SPK_DSP_LOOKAHEAD") * 1_000_000 // rate

        def value(src: str, field: str, default: int) -> int:
            m = re.search(rf"\.{field} = (\w+)", src)
            if not m:
                return default
            v = m.group(1)
            if v.isdigit():
                return int(v)
            local = re.search(rf"^#define {v} (\d+)", src, re.M)
            return int(local.group(1)) if local else define(dma_h, v)

        for board in BLE_BOARDS:
            with self.subTest(board=board):
                src = (MUSE / "boards" / board).read_text()
                desc = value(src, "i2s_dma_desc", 0) or define(dma_h, "MUSE_AUDIO_DMA_DEFAULT_DESC")
                frames = value(src, "i2s_dma_frames", 0) or define(dma_h, "MUSE_AUDIO_DMA_DEFAULT_FRAMES")
                floor = player + desc * frames * 1_000_000 // rate
                if ".speaker_speech_chain = true" in src:
                    floor += lookahead
                self.assertLessEqual(floor, APPS_LIVE_DEPTH_US, f"live floor {floor} us")

    def test_a_talk_press_clears_a_ble_gadget_boards_speaker(self) -> None:
        for board in BLE_BOARDS:
            with self.subTest(board=board):
                src = (MUSE / "boards" / board).read_text()
                attach = src.find("muse_audio_attach_tx(tx)")
                self.assertGreater(attach, 0, "the TX channel is never handed to muse_audio")
                self.assertLess(attach, src.find("i2s_channel_enable(tx)"), "handed over after the channel is enabled")

    def test_every_ble_gadget_board_has_a_safe_key(self) -> None:
        for board in BLE_BOARDS:
            with self.subTest(board=board):
                self.assertIn(".safe_key = safe_key,", (MUSE / "boards" / board).read_text())


if __name__ == "__main__":
    unittest.main()
