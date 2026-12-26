# For the PS5's installed starter: the PS5 build image, and what ps5-native-app-boilerplate and the drawing of the messages need besides.
FROM sb-ps5:0.50
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends ninja-build librsvg2-bin fontconfig python3-pil >/dev/null \
    && rm -rf /var/lib/apt/lists/*
