"""The packed characters (clawd.py) as the app unpacks and draws them (apps/clawdmeter/character.h)."""
from pathlib import Path
import random
import subprocess
import tempfile
import unittest

import clawd

HARNESS = r"""
#include <assert.h>
#include <stdio.h>
#include "%(app)s/../../esp32/components/muse_apps/sdk/charm.h"
enum { CLAUDE, CODEX };
static const int accents[] = {0, 0};
#define ART "%(art)s"
#include "%(app)s/character.h"
int32_t ui_create(int32_t t, int32_t p) { return 1; }
int32_t ui_set(int32_t o, int32_t p, int32_t v) { return 0; }
int32_t ui_align(int32_t o, int32_t a, int32_t x, int32_t y) { return 0; }
int32_t sys_info(int32_t k) { return 480; }
int32_t sys_millis(void) { return 0; }
int32_t sys_timer(int32_t id, int32_t ms, int32_t r) { return 0; }
int32_t sys_timer_stop(int32_t id) { return 0; }
int32_t cv_fill(int32_t c, int32_t color) { return 0; }
int32_t cv_rect(int32_t c, int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, int32_t color) { return 0; }
void image_set_scale(int32_t o, int32_t s) {}
void image_set_antialias(int32_t o, int32_t on) {}
int32_t cv_pixels(int32_t c, int32_t x, int32_t y, int32_t w, int32_t h, const void *data, int32_t len)
{
    assert(h == 1 && len == w * 2);
    for (int i = 0; i < w; i++) printf("%%d ", ((const unsigned short *)data)[i]);
    return 0;
}
int main(void)
{
    for (playing = scenes; playing < scenes + sizeof(scenes) / sizeof(scenes[0]); playing++) {
        unpack(playing->packed);
        for (frame = 0; frame < playing->count; frame++) draw_frame();
        puts("");
    }
    return 0;
}
"""


class Clawd(unittest.TestCase):
    def test_every_picture_comes_back(self):
        dice = random.Random(1)
        palette = [0, *range(100, 115)]
        noise = [[dice.randrange(16) for _ in range(13 * 7)] for _ in range(3)]   # an odd number of pixels
        still = [[(x // 9 + y) % 3 for y in range(40) for x in range(55)]] * 2
        moving = [[int(abs(x - i) < 9) for y in range(30) for x in range(50)] for i in range(40)]
        found = [("IDLE", 3, 2, 13, noise, [330, 90, 80], (0, 2), palette),
                 ("WORKING", 0, 0, 55, still, [1920, 80], (0, 1), palette),
                 ("FAST", 5, 0, 50, moving, [80] * 40, (3, 30), palette),
                 ("HAPPY", 0, 0, 2, [[1, 2]], [100], (0, 0), palette)]
        with tempfile.TemporaryDirectory() as tmp:
            art, source, binary = (Path(tmp) / name for name in ("art.h", "test.c", "test"))
            art.write_text(clawd.header([("CLAUDE", found)]))
            source.write_text(HARNESS % {"app": clawd.ROOT / "apps/clawdmeter", "art": art})
            subprocess.run(["cc", "-std=gnu11", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            source, "-o", binary], check=True)
            drawn = subprocess.run([binary], check=True, capture_output=True, text=True).stdout.splitlines()
        self.assertEqual([[int(n) for n in line.split()] for line in drawn],
                         [[palette[c] for picture in scene[4] for c in picture] for scene in found])


if __name__ == "__main__":
    unittest.main()
