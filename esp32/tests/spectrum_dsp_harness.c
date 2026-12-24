/* The spectrum's signal maths (components/muse/muse_spectrum_dsp.c) against signals whose place, strength and time are known. */
#include <stdio.h>
#include <stdlib.h>

#include "spectrum_band.h"

static int s_failed;
#define CHECK(ok, ...) do { if (!(ok)) { s_failed++; printf("%d: %s: ", __LINE__, #ok); printf(__VA_ARGS__); puts(""); } } while (0)

static muse_spectrum_t s_spectrum;
static uint16_t s_density[MUSE_SPECTRUM_DENSITY_DB][MUSE_SPECTRUM_LEVELS];
static muse_spectrum_sweep_t s_sweep;

static double level_mhz(int level) { return 2404.5 + level * 0.3125; }
static int level_at(double mhz) { return (int)lround((mhz - 2404.5) / 0.3125); }

static void hear(const uint32_t *words, int count)
{
    muse_spectrum_snapshot_t heard;
    if (muse_spectrum_hear(&s_spectrum, words, count, &heard)) muse_spectrum_add(&s_spectrum, &heard);
}

static void add(double offset) { hear(band_heard(offset), BAND_SAMPLES); }
static void take(void) { CHECK(muse_spectrum_take(&s_spectrum, &s_sweep), "nothing to take"); }
/* Knows the noise, as after a moment on the air. */
static void start(void)
{
    memset(s_density, 0, sizeof(s_density));
    muse_spectrum_init(&s_spectrum, s_density);
    for (int i = 0; i < 10; i++) band_quiet(), add(0);
    take();
}
static int loudest(void)
{
    int most = 0;
    for (int i = 1; i < MUSE_SPECTRUM_LEVELS; i++) if (s_sweep.level[i] > s_sweep.level[most]) most = i;
    return most;
}
/* The most outside `apart` levels of `middle`. */
static int elsewhere(int middle, int apart)
{
    int most = 0;
    for (int i = 0; i < MUSE_SPECTRUM_LEVELS; i++) if (abs(i - middle) > apart && s_sweep.level[i] > most) most = s_sweep.level[i];
    return most;
}

static void test_noise(void)
{
    muse_spectrum_init(&s_spectrum, s_density);
    CHECK(!muse_spectrum_take(&s_spectrum, &s_sweep), "took nothing");
    hear(band_words, 1000);   /* too short to tell */
    CHECK(!muse_spectrum_take(&s_spectrum, &s_sweep), "took nothing");
    start();
    CHECK(s_sweep.level[loudest()] <= 3, "noise at %d dB", s_sweep.level[loudest()]);
    for (int c = 0; c < 13; c++) CHECK(!s_sweep.busy[c], "channel %d busy with noise", c + 1);
    CHECK(!muse_spectrum_take(&s_spectrum, &s_sweep), "took it twice");
    band_quiet(), add(60), take();
    CHECK(s_sweep.level[loudest()] <= 3, "the radio's offset shows as %d dB", s_sweep.level[loudest()]);
}

/* A tone shows at its own frequency, as strong as it is, and nowhere else. */
static void test_tones(void)
{
    start();
    for (int level = 0; level < MUSE_SPECTRUM_LEVELS; level += 7) {
        if (level == 119) continue;   /* beside the offset that is taken out */
        band_quiet(), band_tone(level_mhz(level), 30, 0, 0, BAND_SAMPLES), add(0), take();
        CHECK(loudest() == level, "%.4f MHz shows at %.4f", level_mhz(level), level_mhz(loudest()));
        CHECK(abs(s_sweep.level[level] - 30) <= 1, "30 dB shows as %d", s_sweep.level[level]);
        CHECK(elsewhere(level, 3) <= 3, "%d dB away from the tone", elsewhere(level, 3));
    }
    for (int db = 10; db <= 60; db += 10) {
        band_quiet(), band_tone(2462, db, 0, 0, BAND_SAMPLES), add(0), take();
        CHECK(abs(s_sweep.level[level_at(2462)] - db) <= 1, "%d dB shows as %d", db, s_sweep.level[level_at(2462)]);
    }
    band_quiet(), band_tone(2403.6, 40, 0, 0, BAND_SAMPLES), band_tone(2480.4, 40, 0, 0, BAND_SAMPLES), add(0), take();
    CHECK(elsewhere(-9, 12) <= 3 || loudest() >= 236, "a signal past the band's end shows inside it");
    band_quiet(), band_tone(2430, 35, 0, 0, BAND_SAMPLES), band_tone(2431.25, 35, 0, 0, BAND_SAMPLES), add(0), take();
    CHECK(s_sweep.level[level_at(2430)] >= s_sweep.level[level_at(2430.625)] + 10, "two tones 1.25 MHz apart run together");
}

/* The strongest snapshot counts, and only until it is taken. */
static void test_strongest(void)
{
    static const int DB[] = { 12, 33, 20 };
    start();
    for (int i = 0; i < 3; i++) band_quiet(), band_tone(2420, DB[i], 0, 0, BAND_SAMPLES), add(0);
    take();
    CHECK(abs(s_sweep.level[level_at(2420)] - 33) <= 1, "33 dB shows as %d", s_sweep.level[level_at(2420)]);
    band_quiet(), add(0), take();
    CHECK(s_sweep.level[level_at(2420)] <= 3, "it stays at %d dB", s_sweep.level[level_at(2420)]);
}

static void test_wifi(void)
{
    start();
    for (int channel = 1; channel <= 13; channel++) {
        int middle = level_at(2407 + 5 * channel), sum = 0, count = 0;
        band_quiet(), band_wifi(channel, 25, 0, BAND_SAMPLES), add(0), take();
        for (int i = middle - 24; i <= middle + 24; i++) if (i >= 0 && i < MUSE_SPECTRUM_LEVELS && i != middle) sum += s_sweep.level[i], count++;
        CHECK(abs(sum / count - 25) <= 1, "channel %d: 25 dB shows as %d", channel, sum / count);
        CHECK(elsewhere(middle, 52) <= 5, "channel %d spreads: %d dB", channel, elsewhere(middle, 52));   /* a symbol's edges do, a little */
        CHECK(s_sweep.busy[channel - 1] == 100, "channel %d is %d%% busy", channel, s_sweep.busy[channel - 1]);
        for (int c = 1; c <= 13; c++) if (abs(c - channel) >= 5) CHECK(!s_sweep.busy[c - 1], "%d is busy from %d", c, channel);
    }
    /* A share of the time, in one snapshot and over many. */
    for (int share = 20; share <= 80; share += 30) {
        band_quiet(), band_wifi(6, 20, 0, BAND_SAMPLES * share / 100), add(0), take();
        CHECK(abs(s_sweep.busy[5] - share) <= 7, "%d%% shows as %d%%", share, s_sweep.busy[5]);
        for (int i = 0; i < 200; i++) {
            band_quiet();
            if (i * share / 100 != (i + 1) * share / 100) band_wifi(6, 20, 0, BAND_SAMPLES);
            add(0);
        }
        take();
        CHECK(abs(s_sweep.busy[5] - share) <= 1, "%d%% shows as %d%%", share, s_sweep.busy[5]);
        CHECK(!s_sweep.busy[0] && !s_sweep.busy[10], "channels 1 and 11 are busy from 6");
    }
}

/* Opened in a home where three networks take most of the band: right within a tenth of a second after one of them pauses. */
static void test_busy_home(void)
{
    muse_spectrum_init(&s_spectrum, s_density);
    for (int i = 0; i < 5; i++) {
        band_quiet();
        for (int channel = 1; channel <= (i ? 6 : 11); channel += 5) band_wifi(channel, 25, 0, BAND_SAMPLES);
        add(0);
    }
    take();
    int middle = level_at(2437), sum = 0;
    for (int i = middle - 24; i < middle; i++) sum += s_sweep.level[i];
    CHECK(abs(sum / 24 - 25) <= 2, "25 dB shows as %d", sum / 24);
}

/* A strong router's spill doesn't make the channels past it busy, nor does a weak signal its own. */
static void test_not_busy(void)
{
    start();
    band_quiet(), band_wifi(6, 38, 0, BAND_SAMPLES), add(0), take();
    CHECK(s_sweep.busy[5] == 100 && s_sweep.busy[0] <= 7 && s_sweep.busy[10] <= 7 /* a slice */, "%d%%, %d%%, %d%%", s_sweep.busy[0], s_sweep.busy[5], s_sweep.busy[10]);
    band_quiet(), band_wifi(6, 9, 0, BAND_SAMPLES), band_wifi(11, 15, 0, BAND_SAMPLES), add(0), take();
    CHECK(!s_sweep.busy[5] && s_sweep.busy[10] == 100, "9 dB is %d%% busy, 15 dB %d%%", s_sweep.busy[5], s_sweep.busy[10]);
}

/* What stays on the air doesn't fade into the noise, and a full band doesn't pass for it. */
static void test_noise_stays(void)
{
    enum { MINUTE = 60 * 40 };
    start();
    band_quiet(), band_tone(2450, 20, 0, 0, BAND_SAMPLES), band_wifi(1, 20, 0, BAND_SAMPLES);
    for (int i = 0; i < MINUTE; i++) add(0);
    take();
    CHECK(abs(s_sweep.level[level_at(2450)] - 20) <= 2, "20 dB shows as %d after a minute", s_sweep.level[level_at(2450)]);
    band_quiet();
    for (int channel = 1; channel <= 13; channel += 3) band_wifi(channel, 20, 0, BAND_SAMPLES);
    for (int i = 0; i < MINUTE; i++) add(0);
    take();
    CHECK(s_sweep.level[level_at(2436)] >= 17, "a full band shows as %d dB after a minute", s_sweep.level[level_at(2436)]);
    muse_spectrum_init(&s_spectrum, s_density);   /* opened while it is full */
    add(0), take();
    band_quiet(), band_tone(2450, 20, 0, 0, BAND_SAMPLES), add(0), take();
    CHECK(abs(s_sweep.level[level_at(2450)] - 20) <= 1, "20 dB shows as %d after a full band", s_sweep.level[level_at(2450)]);
}

/* On the air in every fourth snapshot: the most is all of it, the average a quarter, and the density has both levels. */
static void test_average_and_density(void)
{
    static muse_spectrum_density_t density;
    start();
    for (int i = 0; i < 6000; i++) {
        if (i < 4000) band_quiet();
        if (i < 4000 && i % 4 == 0) band_tone(2425, 30, 0, 0, BAND_SAMPLES);   /* Zigbee's channel 15, and off the air after a while */
        if (i == 4000) take(), muse_spectrum_take_density(&s_spectrum, density), band_quiet();
        add(0);
    }
    int at = level_at(2425), often = 0, quiet = 0;
    CHECK(abs(s_sweep.level[at] - 30) <= 1 && abs(s_sweep.average[at] - 24) <= 1, "most %d, average %d", s_sweep.level[at], s_sweep.average[at]);
    CHECK(s_sweep.average[level_at(2460)] <= 1, "noise averages %d dB", s_sweep.average[level_at(2460)]);
    for (int c = 0; c < MUSE_SPECTRUM_ZIGBEE; c++) CHECK(abs(s_sweep.zigbee[c] - (c == 4 ? 25 : 0)) <= 1, "Zigbee %d is %d%% busy", c + 11, s_sweep.zigbee[c]);
    for (int db = 28; db <= 32; db++) often += density[MUSE_SPECTRUM_DENSITY_DB - 1 - db][at] * density[MUSE_SPECTRUM_DENSITY_DB - 1 - db][at];
    for (int db = 0; db <= 3; db++) quiet += density[MUSE_SPECTRUM_DENSITY_DB - 1 - db][at] * density[MUSE_SPECTRUM_DENSITY_DB - 1 - db][at];
    CHECK(abs(often * 100 / 65025 - 25) <= 3 && abs(quiet * 100 / 65025 - 75) <= 3, "there %d%%, quiet %d%%", often * 100 / 65025, quiet * 100 / 65025);
    const int before = often;
    muse_spectrum_take_density(&s_spectrum, density);
    often = 0;
    for (int db = 28; db <= 32; db++) often += density[MUSE_SPECTRUM_DENSITY_DB - 1 - db][at] * density[MUSE_SPECTRUM_DENSITY_DB - 1 - db][at];
    CHECK(often > 0 && often < before / 2, "it doesn't fade: %d, then %d", before, often);
}

/* Samples at the converter's ends, and ones that never change. */
static void test_extremes(void)
{
    start();
    band_quiet(), band_tone(2422, 90, 0, 0, BAND_SAMPLES), add(0), take();
    CHECK(loudest() == level_at(2422), "too strong a tone shows at %.4f MHz", level_mhz(loudest()));
    static uint32_t same[BAND_SAMPLES + 5000];
    for (int i = 0; i < BAND_SAMPLES + 5000; i++) same[i] = band_word(7, -300);
    start();
    hear(same, BAND_SAMPLES + 5000);   /* a capture that failed says nothing, */
    CHECK(!muse_spectrum_take(&s_spectrum, &s_sweep), "took it");
    band_quiet(), add(0), take();                                /* and does no harm */
    CHECK(s_sweep.level[loudest()] <= 3, "noise at %d dB after it", s_sweep.level[loudest()]);
}

/* The fast transform against the sum it stands for, with an even and an odd number of halvings. */
static void test_fft(void)
{
    static muse_complex_t in[512], out[512];
    for (int n = 2; n <= 512; n *= 2) {
        for (int i = 0; i < n; i++) in[i] = out[i] = (muse_complex_t){ (float)(band_chance() - 0.5), (float)(band_chance() - 0.5) };
        muse_fft(out, n);
        for (int k = 0; k < n; k++) {
            double re = 0, im = 0;
            for (int i = 0; i < n; i++) {
                double c = cos(BAND_TAU * k * i / n), d = -sin(BAND_TAU * k * i / n);
                re += in[i].re * c - in[i].im * d, im += in[i].re * d + in[i].im * c;
            }
            CHECK(hypot(re - out[k].re, im - out[k].im) < 1e-4 * sqrt(n), "n %d, bin %d", n, k);
        }
    }
}

int main(void)
{
    test_fft();
    test_noise();
    test_tones();
    test_strongest();
    test_wifi();
    test_busy_home();
    test_not_busy();
    test_noise_stays();
    test_average_and_density();
    test_extremes();
    if (!s_failed) puts("ok");
    return s_failed != 0;
}
