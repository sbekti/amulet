# The amulet development image: ESP-IDF v6.0.3 at the digest the release
# workflow pins, plus the packages the host tests and
# the UI simulator install on top of it.
FROM espressif/idf:v6.0.3@sha256:54278f2c01e6e759502e2f04c9103589c17528923426f4d63193490c7a08f555

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        libmbedtls-dev libjpeg-dev pkg-config libssl-dev openssl ffmpeg nodejs procps lsof \
        libsdl2-dev \
    && rm -rf /var/lib/apt/lists/*

# Into ESP-IDF's Python environment, as CI does: numpy for the mirror tests,
# Pillow (avatar_pixel/requirements.txt) for the pixel-avatar tests and
# for converting simulator screenshots, and pytest for the device tests.
RUN bash -c '. "$IDF_PATH/export.sh" > /dev/null && pip install -q --no-cache-dir "numpy>=1.26" "Pillow>=12.1,<14" "pytest==9.2.0"'
