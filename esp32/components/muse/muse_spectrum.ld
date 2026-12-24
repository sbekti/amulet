/* MUSE_SPECTRUM_RAM: the radio writes there. */
ASSERT(_heap_start <= 0x3FCD0000, "Static RAM reaches the bank Spectrum listens into")
