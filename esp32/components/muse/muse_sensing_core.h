#pragma once

/*
 * How much each of a Wi-Fi channel's frequencies is disturbed by what moves nearby. Pure C (tests/test_sensing.py).
 *
 * With nothing moving, the power received on a frequency is a constant and noise, and one frame's noise says nothing about the
 * next one's: the autocorrelation from frame to frame is about 0. What moves changes the power slowly, compared with the frames,
 * and takes it toward 1, however strong the signal is (Feng Zhang's thesis, chapter 4.2, WiDetect:
 * https://kjrayliu.org/alumni/thesis/PhD_thesis_fengzhang.pdf). A person who sits still can't be told from an empty room.
 */

#include <stdbool.h>
#include <stdint.h>

#define MUSE_SENSING_HZ 100
#define MUSE_SENSING_BINS 52      /* the legacy training field's, from the lowest frequency up */
#define MUSE_SENSING_FRAMES 60    /* 0.6 s, and longer where the answers are slower */
#define MUSE_SENSING_FEW 24       /* the first levels, and from there on more certain ones */
#define MUSE_SENSING_CSI 128      /* bytes: 64 bins, 0 to 31 and -32 to -1, imaginary and real */

typedef struct {
    float power[MUSE_SENSING_FRAMES][MUSE_SENSING_BINS];   /* of the frame's mean, which takes the receiver's gain out */
    uint32_t us[MUSE_SENSING_FRAMES];
    int next, count;
} muse_sensing_core_t;

/* Takes a frame. wide: its network has a second channel, and the bins are in plain order around the 33rd. False if it came too soon
 * after the last one: it was no answer to a ping of ours. */
bool muse_sensing_add(muse_sensing_core_t *s, uint32_t us, const int8_t csi[MUSE_SENSING_CSI], bool wide);
/* Each frequency's autocorrelation, -1 to 1 as -127 to 127, less while there are fewer frames than MUSE_SENSING_FRAMES. A still one's is as often under 0 as over it, so a mean over them needs
 * both. False while too few frames came at the right pace. */
bool muse_sensing_levels(const muse_sensing_core_t *s, int8_t levels[MUSE_SENSING_BINS]);
