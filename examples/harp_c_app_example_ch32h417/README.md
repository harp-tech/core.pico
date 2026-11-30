# Harp C App Example (CH32H417)
A minimal Harp device for the WCH CH32H417 (V3F core). It enumerates as a USB3 SuperSpeed CDC device and falls back to USB2 if needed. The Harp synchronizer input is on USART3 RX (PB11).

## Prerequisites
You need a RISC-V GCC toolchain and WCH's CH32H417 EVT. For example, on Linux x64:
````
mkdir -p ~/opt && cd ~/opt
curl -L https://github.com/xpack-dev-tools/riscv-none-elf-gcc-xpack/releases/download/v14.2.0-3/xpack-riscv-none-elf-gcc-14.2.0-3-linux-x64.tar.gz | tar xz
git clone --depth 1 https://github.com/openwch/ch32h417.git
````
See [Installing the RISC-V Toolchain](../../README.md#installing-the-risc-v-toolchain) for macOS, Windows, and other options.

## Building
With the paths from the steps above:
````
cmake -B build -DCH32H417_EVT_PATH=$HOME/opt/ch32h417/EVT/EXAM/SRC \
      -DRISCV_TOOLCHAIN_PATH=$HOME/opt/xpack-riscv-none-elf-gcc-14.2.0-3/bin
cd build
make
````
In general:
````
cmake -B build -DCH32H417_EVT_PATH=/path/to/ch32h417/EVT/EXAM/SRC \
      -DRISCV_TOOLCHAIN_PATH=/path/to/riscv-none-elf-gcc/bin
cd build
make
````
The toolchain file `../../firmware/cmake/ch32h417_toolchain.cmake` is used by default.
Flash `build/harp_c_app_example_ch32h417.hex` (or `.bin`) with WCH-LinkUtility or `wlink`.

See the [CH32H417 section](../../README.md#using-this-library-on-the-wch-ch32h417) of the main README for options and caveats.
