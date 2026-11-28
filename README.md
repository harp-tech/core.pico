# Harp Pico Core

An RP2040 and RP2350 (ARM) Harp Core (with experimental support for the [WCH CH32H417](#using-this-library-on-the-wch-ch32h417) over USB3 SuperSpeed) that implements the [Harp Protocol](https://harp-tech.org/protocol/BinaryProtocol-8bit.html) to serve as the basis of a custom Harp device.

## Features
* Synchronization to an external Harp Clock Synchronizer signal
* Parsing incoming [Harp Protocol](https://harp-tech.org/protocol/BinaryProtocol-8bit.html) request messages
* Dispatching request messages to the appropriate register
* Sending Harp-compliant timestamped reply messages

## Examples
See the [examples](./examples) folder to get a feel for incorporating the harp core into your own project.

Additionally, here are a few examples from real world devices using the Pico Harp Core as a submodule:
* [harp.device.environment-sensor](https://github.com/AllenNeuralDynamics/harp.device.environment_sensor)
* [harp.device.valve-controller](https://github.com/AllenNeuralDynamics/harp.device.valve-controller)
* [harp.device.white-rabbit](https://github.com/AllenNeuralDynamics/harp.device.white-rabbit)
* [harp.device.lickety-split](https://github.com/AllenNeuralDynamics/harp.device.lickety-split)
* [harp.device.sniff-detector](https://github.com/AllenNeuralDynamics/harp.device.sniff-detector)
* [harp.device.treadmill](https://github.com/AllenNeuralDynamics/harp.device.treadmill)
* [harp.device.cuttlefish](https://github.com/AllenNeuralDynamics/harp.device.cuttlefish)
* [harp.device.quac](https://github.com/AllenNeuralDynamics/harp.device.quad-dac)
* [harp.device.hobgoblin](https://github.com/harp-tech/device.hobgoblin)
* [harp.pico.cam-trigger](https://github.com/AllenNeuralDynamics/harp.pico.cam-trigger)
* [harp.pico.ephys-sync](https://github.com/AllenNeuralDynamics/harp.pico.ephys-sync)

---
# Using this Library
The easiest way to use this library is to include it as submodule in your project.
To see how to structure your project to incorporate the Pico Harp Core as a library, see the examples above--or read on.

## Install the Pico SDK
Download (or clone) the [Pico SDK](https://github.com/raspberrypi/pico-sdk) to a known folder on your PC.
(This folder does not need to be a sub-folder of your project.)
From the Pico SDK project root folder, install the Pico SDK's dependencies with:
````
git submodule update --init --recursive
````
## Install the Harp Core as a submodule
Next, in a sub-folder of your project, add **core.pico** as a submodule with:
````
git submodule add git@github.com:harp-tech/core.pico.git
````

## Setup your Project's CMakeLists.txt

At the top of your project's CMakeLists.txt, if you are using the RP2350, you must add the following lines
```cmake
set(PICO_BOARD pico2)
set(PICO_PLATFORM rp2350-arm-s)
```
If you are using the RP2040, omit the lines above to take the default option.

Following the optional lines above you will need to include and initialize the Pico SDK. You can do so with:
````cmake
include(${PICO_SDK_PATH}/pico_sdk_init.cmake)
pico_sdk_init()
````

You must also point to the folder of the **core.pico**'s (i.e this library's) CMakeLists.txt with
````cmake
add_subdirectory(/path/to/cmakelist_dir build) # Path to core.pico's CMakeLists.txt
````
(Note that you must change `path/to/cmakelist_dir` above to the actual path of this project's CMakeLists.txt.)

At the linking step, you can link against the Harp core libraries with:
````cmake
target_link_libraries(${PROJECT_NAME} harp_c_app harp_sync pico_stdlib)
````

## Point to the Pico SDK
Recommended, but optional: define the `PICO_SDK_PATH` environment variable to point to the location where the pico-sdk was downloaded. i.e:
````
PICO_SDK_PATH=/home/username/projects/pico-sdk
````
On Linux, it may be preferrable to put this in your `.bashrc` file.

## Compiling the Firmware

### Without an IDE
From this directory, create a directory called build, enter it, and invoke cmake with:
````
mkdir build
cd build
cmake ..
````
If you did not define the `PICO_SDK_PATH` as an environment variable, you must pass it in here like so:
````
mkdir build
cd build
cmake -DPICO_SDK_PATH=/path/to/pico-sdk ..
````
After this point, you can invoke the auto-generated Makefile with `make`

## Flashing the Firmware
Press-and-hold the Pico's BOOTSEL button and power it up (i.e: plug it into usb).
At this point you do one of the following:
* drag-and-drop the created **\*.uf2** file into the mass storage device that appears on your pc.
* flash with [picotool](https://github.com/raspberrypi/picotool)

---

# Using this Library on the WCH CH32H417
> [!WARNING]
> CH32H417 support is experimental and has not yet been thoroughly tested.

The CH32H417 port (V3F core) talks to the PC as a USB CDC-ACM serial device over the chip's **USB3 SuperSpeed (USBSS)** controller.
If a SuperSpeed link can't be trained (USB2-only host, cable, or hub), it falls back to the USBHS controller at High/Full Speed automatically.
The Harp Core API is the same as on the Pico.

## Prerequisites
* A RISC-V GCC: [xPack riscv-none-elf-gcc](https://xpack-dev-tools.github.io/riscv-none-elf-gcc-xpack/) or the MounRiver Studio toolchain (`riscv-wch-elf-`).
* WCH's CH32H417 EVT, which provides the device headers, peripheral library, startup code, and linker script. Clone [openwch/ch32h417](https://github.com/openwch/ch32h417); this repo does not redistribute those files.
* CMake 3.13+ and a build tool such as Make or Ninja.

### Installing the RISC-V Toolchain
The port is built and checked with [xPack riscv-none-elf-gcc 14.2.0-3](https://github.com/xpack-dev-tools/riscv-none-elf-gcc-xpack/releases/tag/v14.2.0-3).
It's a self-contained archive, so it doesn't need root access or a system-wide install.

On Linux (x64) or macOS:
````
mkdir -p ~/opt && cd ~/opt
# Linux x64. Use linux-arm64, darwin-arm64 (Apple Silicon), or darwin-x64 as needed.
curl -LO https://github.com/xpack-dev-tools/riscv-none-elf-gcc-xpack/releases/download/v14.2.0-3/xpack-riscv-none-elf-gcc-14.2.0-3-linux-x64.tar.gz
tar xf xpack-riscv-none-elf-gcc-14.2.0-3-linux-x64.tar.gz
~/opt/xpack-riscv-none-elf-gcc-14.2.0-3/bin/riscv-none-elf-gcc --version
````
On macOS, if Gatekeeper blocks the binaries, run `xattr -dr com.apple.quarantine ~/opt/xpack-riscv-none-elf-gcc-14.2.0-3`.

On Windows, download `xpack-riscv-none-elf-gcc-14.2.0-3-win32-x64.zip` from the same release page and extract it, for example to `C:\xpack`.

Alternatively, install it with [xpm](https://xpack.github.io/xpm/) (`xpm install --global @xpack-dev-tools/riscv-none-elf-gcc@14.2.0-3`), or use the `riscv-wch-elf-` toolchain bundled with [MounRiver Studio](http://www.mounriver.com/).

To point the build at the toolchain, do one of the following:
* Pass `-DRISCV_TOOLCHAIN_PATH=<toolchain>/bin` to CMake.
* Set the environment variable: `export RISCV_TOOLCHAIN_PATH=~/opt/xpack-riscv-none-elf-gcc-14.2.0-3/bin`.
* Add that `bin` directory to your `PATH`.

The toolchain file auto-detects the `riscv-none-elf-`, `riscv-wch-elf-`, `riscv32-unknown-elf-`, and `riscv64-unknown-elf-` prefixes.

### Getting the EVT
````
git clone --depth 1 https://github.com/openwch/ch32h417.git ~/opt/ch32h417
````
Then pass `-DCH32H417_EVT_PATH=$HOME/opt/ch32h417/EVT/EXAM/SRC` to CMake.

## Building
Set `HARP_PLATFORM=CH32H417` and use the provided toolchain file.
See [examples/harp_c_app_example_ch32h417](./examples/harp_c_app_example_ch32h417) for a complete project:
````
cd examples/harp_c_app_example_ch32h417
cmake -B build -DCMAKE_TOOLCHAIN_FILE=../../firmware/cmake/ch32h417_toolchain.cmake \
      -DCH32H417_EVT_PATH=/path/to/ch32h417/EVT/EXAM/SRC \
      -DRISCV_TOOLCHAIN_PATH=/path/to/toolchain/bin
cmake --build build
````
The build produces `.elf`, `.hex`, and `.bin` files. Flash them with WCH-LinkUtility or `wlink`.
Your application links the same `harp_c_app`/`harp_core` and `harp_sync` targets, and calls `harp_ch32h417_add_executable_outputs(<target>)`. This adds the startup code and linker script.

CMake options:
* `CH32H417_EVT_PATH` (required): the EVT `EXAM/SRC` directory.
* `CH32H417_USER_CONFIG_DIR`: a directory with your `ch32h417_conf.h`, `system_ch32h417.c`, and `system_ch32h417.h`. Defaults to the EVT's `USBSS/DEVICE/CH372Device/V3F/User`, which sets up the clocks for a **25 MHz HSE**.
* `CH32H417_LINKER_SCRIPT`: defaults to the EVT's `Link_v3f.ld`.

Compile definitions:
* `USBD_VID`, `USBD_PID`: replace the WCH defaults with your own IDs.
* `USBD_MANUFACTURER`, `USBD_PRODUCT`, `USBD_MAX_POWER_MA`.
* `HARP_CH32_CDC_TX_BUFSIZE`: TX ring size, a power of 2; default 4096.
* `HARP_CH32_UNIQUE_ID_ADDR`: default `0x1FFFF7E8`.
* `HARP_CH32_TIMER_CLK_HZ`: overrides the auto-detected TIM9/TIM12 clock.
* `HARP_CH32_WCH_INTERRUPT_FAST`: define this when using WCH's GCC to use `interrupt("WCH-Interrupt-fast")` ISRs.

## Application Requirements
* At the start of `main()`, call `SystemInit()` and `SystemAndCoreClockUpdate()`, then `__libc_init_array()` (WCH's startup code doesn't run C++ static constructors). Create the `HarpCApp`/`HarpCore` afterwards, because it starts the USB stack.
* Synchronizer: call `HarpSynchronizer::init(USARTx, rx_port, rx_pin, rx_af)`, and route the USART's interrupt with `HARP_SYNC_USART_IRQ_HANDLER(USARTx_IRQHandler)`.
* Reserved by the core: TIM9 (64-bit microsecond timebase), TIM12 (USB3→USB2 fallback timer), USBSS, and USBHS, along with their interrupt handlers.
* Writing `1` to the reset-to-bootloader bit reboots into the WCH system bootloader (`SystemReset_StartMode(Start_Mode_BOOT)`).

# Using Bonsai
Native packages exist in Bonsai for communicating with devices that speak Harp protocol.
For more information on reading data or writing commands to your custom new harp device, see the [Harp Tech Bonsai notes](https://harp-tech.org/articles/operators.html).

---
# Power Usage 
* It is possible to *just* use the `HarpSynchronizer` or *just* use the `HarpCApp` as standalone entities.
* Several utility functions to convert betweeen local and system time exist
  * if events from *Harp Time* need to be scheduled in *system time*.
  * if events in system time need to be timestamped in *Harp time*.

---
# Developer Notes
### Bumping the Version
There are two semantic versions to keep track of:
* `HARP_VERSION_MAJOR`, `*_MINOR`, `*_PATCH`
  * tracks the [Harp Protocol Version](https://harp-tech.org/protocol/BinaryProtocol-8bit.html#release-notes) that this library best implements.
  * Bump this version when this library implements features in a future Harp Protocol Version.
* `PICO_CORE_VERSION_MAJOR`, `*_MINOR`, `*_PATCH`
  * is the version of this project. This version can vary freely from `HARP_VERSION_*` and is for tracking the API of the project.
  * Bump this version when you make changes to this library.
 
### Debugging with printf
The Harp Core consumes the USB serial port, so `printf` messages must be rerouted to an available UART port.
The Pico SDK makes this step fairly straightforward. Before calling `printf` you must first setup a UART port with:
````C
#define UART_TX_PIN (0)
#define BAUD_RATE (921600)
stdio_uart_init_full(uart0, BAUD_RATE, UART_TX_PIN, -1) // or uart1, depending on pin
````
To read these messages, you must connect a [3.3V FTDI Cable](https://www.digikey.com/en/products/detail/adafruit-industries-llc/954/7064488?) to the corresponding pin and connect to it with the matching baud rate.

Additionally, in your CMakeLists.txt, you must add     
````cmake
pico_enable_stdio_uart(${PROJECT_NAME} 1) # UART stdio for printf.
````
for each library and executable using `printf` and you must link it with `pico_stdlib`.

### Debugging the Core
`printf` messages are sprinkled throughout the Harp Core code, and they can be conditionally compiled by adding flags to your CMakeLists.txt.

To print out details of every *outgoing* (Device to PC) messages, add:
````cmake
add_definitions(-DDEBUG_HARP_MSG_OUT)
````

To print out details of every *received* (PC to Device) messages, add:
````cmake
add_definitions(-DDEBUG_HARP_MSG_IN)
````

# References
* [Harp Protocol Repo](https://github.com/harp-tech/protocol)
* [pyharp](https://github.com/harp-tech/pyharp) python library for connecting to harp-compliant devices and sending read/writes.
