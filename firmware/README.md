## Setting up the Build Environment
This project should be submoduled into projects that used it.
For the code to compile, the `PICO_SDK_PATH` must be defined.

## Compiling the Firmware

### Without an IDE
From this directory, create a directory called build, enter it, and invoke cmake with:
````
mkdir build
cd build
cmake ..
````
After this point, you can invoke the auto-generated Makefile with `make`

## Flashing the Firmware
Press-and-hold the Pico's BOOTSEL button and power it up (i.e: plug it into usb).
At this point you do one of the following:
* drag-and-drop the created **\*.uf2** file into the mass storage device that appears on your pc.
* flash with [picotool](https://github.com/raspberrypi/picotool)


## Editing the Firmware
If you edit the CMakeLists.txt, you need to update the build folder (or recreate it).
If the build folder already exists, from within it invoke `cmake ..` like above.
Then invoke `make` as usual.

## Implementation Details
Platform-specific code sits behind `inc/harp_platform.h`:
* `harp_platform_pico.h`: RP2040/RP2350 (pico-sdk + TinyUSB). This is the default.
* `harp_platform_ch32h417.h`: WCH CH32H417. It uses the standalone USB3/USB2 CDC-ACM driver in `src/ch32h417/` and is selected with `-DHARP_PLATFORM=CH32H417` (see `cmake/`).
