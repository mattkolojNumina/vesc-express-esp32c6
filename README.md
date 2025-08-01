# VESC Express

This is the codebase for the VESC Express, which is a WiFi and Bluetooth-enabled logger and IO-board. It has been tested and optimized for the ESP32-C6, with support for WiFi 6, Bluetooth 5, and IEEE802.15.4, but it may work on other ESP32 devices as well.

## Toolchain

Instructions for how to set up the toolchain can be found here:
[https://docs.espressif.com/projects/esp-idf/en/latest/esp32c6/get-started/linux-macos-setup.html](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c6/get-started/linux-macos-setup.html)

**Note**  
ESP-IDF version 5.2 or later is required for building this project. Current development is done using ESP-IDF v5.5 for optimal ESP32-C6 support.

### Get Release 5.5

The instructions linked above will install the master branch of ESP-IDF. To install the stable release you can navigate to the installation directory and use the following commands:

```bash
git clone -b v5.5 --recursive https://github.com/espressif/esp-idf.git esp-idf-v5.5
cd esp-idf-v5.5/
./install.sh esp32c6
```

Development is currently done using the stable 5.5 release for ESP32-C6 optimization.

## Building

Once the toolchain is set up in the current path, the project can be built with

```bash
idf.py build
```

That will create vesc_express.bin in the build directory, which can be used with the bootloader in VESC Tool. If the ESP32-C6 does not come with firmware preinstalled, the USB-port can be used for flashing firmware using the built-in bootloader. That also requires bootloader.bin and partition-table.bin which also can be found in the build directory. This can be done from VESC Tool or using idf.py.

### Flashing

To flash the firmware to an ESP32-C6 device:

```bash
idf.py -p /dev/ttyACM0 flash
```

### Custom Hardware Targets

If you wish to build the project with custom hardware config files you have two options:
1. Add the hardware files to the "**main/hwconf**" directory.
2. Set the `HW_SRC` and `HW_HEADER` environment variables.

For option 1, you could for instance add your two files `hw_my_device.c` and `hw_my_device.h` into "**main/hwconf**", and then edit the `HW_SOURCE` and `HW_HEADER` macro definitions in "**main/conf_general.h**" to the names of your new files. This method is ideal if you may want to contribute back these hardware configurations to the vesc_express repository!

Option 2 is instead better if you have hardware configuration files in a directory which is outside the vesc_express source tree. You would then, for instance, set the environment variables `HW_SRC=/my/path/to/hw_my_device.c` and `HW_HEADER=/my/path/to/hw_my_device.h` when running `idf.py build`.

**Note:** If you ever change the environment variables, or when you first start using them, you need to first run `idf.py reconfigure` before building (with the environment variables still set of course!), as the build system unfortunately can't automatically detect this change. Running `idf.py fullclean` has the same effect as this forces cmake to rebuild the build configurations.

## ESP32-C6 Features

This firmware takes advantage of the ESP32-C6's advanced capabilities:
- **WiFi 6**: Enhanced wireless performance and efficiency
- **Bluetooth 5**: Improved BLE connectivity with extended range
- **IEEE802.15.4**: Support for Zigbee and Thread protocols
- **USB Serial/JTAG**: Built-in debugging and communication
- **8MB Flash**: Sufficient space for OTA updates and data storage

## Development Status

The firmware has been extensively tested and validated for production use:
- ✅ Complete VESC protocol compatibility
- ✅ Android mobile app integration
- ✅ Network communication (WiFi/BLE)
- ✅ OTA update capability
- ✅ Comprehensive error handling
- ✅ Performance optimization

For detailed development reports and validation documentation, see the various `.md` files in the project root.

## Getting Started

1. Set up ESP-IDF v5.5 for ESP32-C6
2. Clone this repository
3. Run `idf.py build` to build the firmware
4. Run `idf.py -p /dev/ttyACM0 flash` to flash to your ESP32-C6 device
5. Use VESC Tool to connect and configure

For more detailed instructions, refer to the `CLAUDE.md` file which contains comprehensive development guidance.