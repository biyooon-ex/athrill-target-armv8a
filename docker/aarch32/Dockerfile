# The toolchain image with a compiler and the C and C++ libraries for 32-bit Arm programs (hard float)
FROM athrill-armv8a-toolchain
RUN apt-get update && apt-get install -y --no-install-recommends g++-arm-linux-gnueabihf && rm -rf /var/lib/apt/lists/*
