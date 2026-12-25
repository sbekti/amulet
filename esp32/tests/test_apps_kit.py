"""The app kit, packed by the build and unpacked by the charm, is byte for byte what it was. zlib stands in for the ROM's
inflate, and writes 3 bytes past the end as that can."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

from host_sanitizers import sanitizer_flags

APPS = Path(__file__).resolve().parents[1] / "components/muse_apps"

MINIZ = r"""
#include <stdint.h>
#include <zlib.h>
typedef struct { int unused; } tinfl_decompressor;
typedef enum { TINFL_STATUS_FAILED = -1, TINFL_STATUS_DONE = 0 } tinfl_status;
enum { TINFL_FLAG_PARSE_ZLIB_HEADER = 1, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF = 4 };
#define tinfl_init(d) ((d)->unused = 0)
static tinfl_status tinfl_decompress(tinfl_decompressor *d, const uint8_t *in, size_t *in_len, uint8_t *start, uint8_t *next,
                                     size_t *out_len, int flags) {
    (void)d; (void)flags;
    uLongf got = *out_len;
    int rc = uncompress(start, &got, in, *in_len);
    *out_len = got;
    memset(next + got, 0, 3);
    return rc == Z_OK ? TINFL_STATUS_DONE : TINFL_STATUS_FAILED;
}
"""
MAIN = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "muse_apps_priv.h"
int fail_at;
void *heap_caps_malloc(size_t n, unsigned caps) { (void)caps; return --fail_at == 0 ? NULL : malloc(n); }
void heap_caps_free(void *p) { free(p); }
int main(int argc, char **argv) {
    const char *files[MUSE_APPS_KIT_FILES];
    for (int n = 1; n <= 2; n++) {
        fail_at = n;
        if (muse_apps_kit_open(files)) return 2;
    }
    char *kit = muse_apps_kit_open(files);
    if (!kit) return 3;
    for (int i = 0; i < MUSE_APPS_KIT_FILES; i++) {
        FILE *f = fopen(argv[1 + i], "rb");
        char text[65536];
        size_t n = fread(text, 1, sizeof(text), f);
        fclose(f);
        if (strlen(files[i]) != n || memcmp(files[i], text, n)) return 10 + i;
    }
    free(kit);
    return argc == 1 + MUSE_APPS_KIT_FILES ? 0 : 4;
}
"""


class AppsKit(unittest.TestCase):
    def test_what_is_packed_comes_out(self):
        kit = re.search(r"set\(kit (.*?)\)", (APPS / "CMakeLists.txt").read_text(), re.S)[1]
        files = [APPS / name for name in re.findall(r'"([^"]+)"', kit)]
        priv = (APPS / "muse_apps_priv.h").read_text()
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            subprocess.run([sys.executable, APPS / "pack_kit.py", tmp / "kit.bin", *files], check=True)
            (tmp / "miniz.h").write_text(MINIZ)
            (tmp / "esp_heap_caps.h").write_text("#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\n"
                                                 "void *heap_caps_malloc(size_t n, unsigned caps);\nvoid heap_caps_free(void *p);\n")
            (tmp / "muse_apps_priv.h").write_text("#include <stdbool.h>\n#include <stdint.h>\n#include <stddef.h>\n" + "\n".join(
                re.findall(r"^(?:enum \{ MUSE_APPS_KIT|char \*muse_apps_kit_open).*$", priv, re.M)))
            (tmp / "kit.S").write_text(".data\n.globl _binary_app_kit_bin_start, _binary_app_kit_bin_end\n"
                                       '_binary_app_kit_bin_start: .incbin "kit.bin"\n_binary_app_kit_bin_end: .byte 0\n')
            (tmp / "main.c").write_text(MAIN)
            (tmp / "kit.c").write_text((APPS / "muse_apps_kit.c").read_text())
            subprocess.run([os.environ.get("CC", "cc"), "-g", "-Wall", "-Wno-unused-parameter", *sanitizer_flags(), "-I.",
                            "main.c", "kit.c", "kit.S", "-lz", "-o", "kit"], cwd=tmp, check=True)
            subprocess.run([tmp / "kit", *files], check=True)


if __name__ == "__main__":
    unittest.main()
