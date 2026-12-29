#include "muse_sensing_core.h"

#define FRAME_US (1000000 / MUSE_SENSING_HZ)
#define PAIRS (MUSE_SENSING_FRAMES * 7 / 10)   /* the fewest that count */

bool muse_sensing_add(muse_sensing_core_t *s, uint32_t us, const int8_t csi[MUSE_SENSING_CSI], bool wide)
{
    int last = (s->next + MUSE_SENSING_FRAMES - 1) % MUSE_SENSING_FRAMES;
    if (s->count && us - s->us[last] < FRAME_US / 2) return false;
    float *power = s->power[s->next], mean = 0;
    for (int i = 0; i < MUSE_SENSING_BINS; i++) {
        int tone = i - MUSE_SENSING_BINS / 2 + (i >= MUSE_SENSING_BINS / 2);   /* -26 to -1, 1 to 26 */
        const int8_t *bin = &csi[2 * ((tone + (wide ? 32 : 0)) & 63)];
        power[i] = bin[0] * bin[0] + bin[1] * bin[1];
        mean += power[i] / MUSE_SENSING_BINS;
    }
    for (int i = 0; i < MUSE_SENSING_BINS && mean > 0; i++) power[i] /= mean;
    s->us[s->next] = us;
    s->next = (s->next + 1) % MUSE_SENSING_FRAMES;
    if (s->count < MUSE_SENSING_FRAMES) s->count++;
    return true;
}

bool muse_sensing_levels(const muse_sensing_core_t *s, int8_t levels[MUSE_SENSING_BINS])
{
    if (s->count < MUSE_SENSING_FRAMES) return false;
    bool paired[MUSE_SENSING_FRAMES];   /* with the frame before it: late or lost ones break the pace */
    int pairs = 0;
    for (int n = 0; n < MUSE_SENSING_FRAMES; n++) {
        int at = (s->next + n) % MUSE_SENSING_FRAMES, before = (at + MUSE_SENSING_FRAMES - 1) % MUSE_SENSING_FRAMES;
        paired[at] = n && s->us[at] - s->us[before] < FRAME_US * 3 / 2;
        pairs += paired[at];
    }
    if (pairs < PAIRS) return false;
    for (int i = 0; i < MUSE_SENSING_BINS; i++) {
        float start = s->power[0][i], mean = start, square = 0, along = 0;   /* from start: equal ones leave no remainder */
        for (int n = 0; n < MUSE_SENSING_FRAMES; n++) mean += (s->power[n][i] - start) / MUSE_SENSING_FRAMES;
        for (int n = 0; n < MUSE_SENSING_FRAMES; n++) {
            float d = s->power[n][i] - mean;
            square += d * d;
            if (paired[n]) along += d * (s->power[(n + MUSE_SENSING_FRAMES - 1) % MUSE_SENSING_FRAMES][i] - mean);
        }
        float level = square > 0 ? along / pairs / (square / MUSE_SENSING_FRAMES) : 0;
        levels[i] = (int8_t)(127 * (level < -1 ? -1 : level > 1 ? 1 : level));
    }
    return true;
}
