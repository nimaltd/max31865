# 🌡️ max31865

[![CI](https://github.com/nimaltd/max31865/actions/workflows/ci.yml/badge.svg)](https://github.com/nimaltd/max31865/actions/workflows/ci.yml)
[![Stars](https://img.shields.io/github/stars/nimaltd/max31865?style=social)](https://github.com/nimaltd/max31865)
[![License](https://img.shields.io/badge/license-Apache--2.0-blue)](LICENSE.md)

A driver for the MAX31865 RTD to digital converter, for PT100 and PT1000 temperature sensors, written in C for the STM32 HAL.

One call reads the temperature, from -200 to 850 degrees, and an open or shorted sensor comes back as an error rather than a number. It works on any STM32 family, bare metal or with FreeRTOS or ThreadX.

---

## ✨ What you get

- `max31865_read()` turns the bias on, lets it settle, converts and reads.
  `max31865_read_nb()` does it in the background of your main loop
- PT100 and PT1000, on 2, 3 or 4 wires, with the 50 or 60 Hz filter
- The temperature from the resistance by IEC 60751, above and below 0 degrees,
  to the nearest hundredth. It is worked out in whole numbers, so nothing needs
  floating point or the maths library
- An open sensor, a short, or a pin out of the supply is
  `MAX31865_ERR_FAULT`, with the chip's own fault bits. The temperature stays the
  last good one
- The bias is on only while a read runs, so the sensor does not warm itself
- `max31865_init()` checks that the chip answers, and that the SPI is set up the
  way the chip needs
- The reference resistor and the sensor's resistance at 0 degrees are arguments,
  so each can be calibrated, and boards of every kind share one program
- No configuration file. There is nothing to set
- Small: 2.3 KB of flash on a Cortex-M0, the 64 bit sums included, and 32 bytes
  of RAM for each chip
- Unit tested on every commit, against a chip of the tests' own that keeps the
  datasheet's times, and with every code from -200 to 850 degrees

---

## 📁 Layout

```
src/    max31865.h, max31865.c, max31865_version.h
test/   host unit tests, run on a PC
```

Installed into a project, the code keeps its `src/` folder, with the README, changelog and licence files around it. There is no `test/`: the section below about the tests refers to this repository, not to an installed copy.

`max31865_version.h` is for code that needs to know the version: `#if MAX31865_VERSION >= MAX31865_VERSION_OF(2, 0, 0)`, or `MAX31865_VERSION_STRING` to print it.

---

## ⚙️ Installing it

[libNIMA](https://github.com/nimaltd/libNIMA) copies the library into your project and adds it to your CMake, STM32CubeIDE, Keil, IAR or Makefile project for you. Your project file is backed up first.

Get it once per machine from [its releases page](https://github.com/nimaltd/libNIMA/releases/latest): the installer for Windows, macOS or Linux, which puts the `libnima` command on your PATH as well.

Then, from the root of your STM32 project:

```bash
libnima nimaltd/max31865
```

max31865 waits through [osal](https://github.com/nimaltd/osal), so libNIMA puts that in first, and asks for its folder like any library. If it is in your project already, it is kept, and nothing is asked.

### From a downloaded zip

Downloaded this repository with **Code**, **Download ZIP**? Give libNIMA the zip in place of `nimaltd/max31865`, with no need to unpack it:

```bash
libnima D:/Downloads/max31865-main.zip
```

Only the files the library needs are copied into your project, and the zip is left alone. An unpacked folder works the same way. On a machine with no internet, give it osal's as well, so it does not try to fetch it: `libnima D:/Downloads/max31865-main.zip D:/Downloads/osal-main.zip`. [libNIMA's README](https://github.com/nimaltd/libNIMA#using-it) has every option, and how to install on a machine with no internet at all.

### Updating, and pinning a version

Run the same command again, and the code is replaced. osal is updated only when max31865 needs a newer one, and your setting in `osal_config.h` is kept.

By default you get the newest code on `main`. To hold a project on one version, add `--ref` with a commit:

```bash
libnima nimaltd/max31865 --ref 15bb996
```

### Or copy the files in by hand

1. Copy `src/max31865.h` and `src/max31865_version.h` into your project's `Core/Inc`
2. Copy `src/max31865.c` into your project's `Core/Src`
3. Copy every header in the `src` folder of [osal](https://github.com/nimaltd/osal) into `Core/Inc`

### Or add the whole repository to a CMake build

If you keep this repository as a submodule rather than installing it:

```cmake
add_subdirectory(osal)     # max31865 needs it, and links it for you
add_subdirectory(max31865)
target_link_libraries(${CMAKE_PROJECT_NAME} nimaltd::max31865)
```

`target_link_libraries` has no `PRIVATE` on purpose. CubeMX links your application without one, and CMake refuses to mix the two forms on one target. The RTOS setting comes from `osal/src/osal_config.h`, beside `osal.h`.

The target is INTERFACE, the same kind `libnima` writes: the sources compile as part of your own target, so they find `main.h` and the HAL with your include paths and defines.

---

## 🔌 Wiring and CubeMX

| Board pin | Goes to |
|---|---|
| VIN | 3.3 V |
| GND | Ground |
| CLK | SPI SCK |
| SDO | SPI MISO |
| SDI | SPI MOSI |
| CS | Any GPIO pin |

The sensor goes to the board's screw terminals, and the board's jumpers say how many wires it has. Close them as the board's maker says for your sensor, and give `max31865_init()` the same number.

The reference resistor is on the board, next to the chip. Read its value off it: 430 ohms, marked `4300` or `431`, is the usual one for a PT100, and 4.3k, marked `4301` or `432`, for a PT1000.

In CubeMX the chip takes one SPI and one pin:

1. The SPI: **Full-Duplex Master**, **Data Size 8 Bits**, **First Bit MSB First**, **Clock Phase (CPHA) 2 Edge**, clock polarity either, and a prescaler that gives 5 MHz at most
2. The pin: **GPIO_Output**, output level **High**, **Output Push Pull**. A user label such as RTD_CS gives you `RTD_CS_GPIO_Port` and `RTD_CS_Pin` in `main.h`

CubeMX starts an SPI at **1 Edge**, and on some families at **4 Bits**. Neither works with this chip, so `max31865_init()` checks the two, and returns `MAX31865_ERR_INVALID` until they are right.

---

## 🚀 Getting started

One PT100 on 3 wires, with a 430 ohm reference. This is the whole program:

```c
#include "max31865.h"

max31865_t rtd;

int main(void)
{
    /* ... HAL init, MX_GPIO_Init(), MX_SPI1_Init() ... */

    max31865_init(&rtd, &hspi1, RTD_CS_GPIO_Port, RTD_CS_Pin, MAX31865_WIRES_3,
                  MAX31865_FILTER_50HZ, 43000, 10000);   /* 430.00 and 100.00 ohms */

    while (1)
    {
        if (max31865_read(&rtd) == MAX31865_ERR_NONE)
        {
            show(rtd.temperature);       /* 2437 is 24.37 degrees Celsius */
        }
    }
}
```

Every call returns `MAX31865_ERR_NONE` when it worked, which is 0. So check for it by name: `if (max31865_read(...))` would mean "if it failed".

The last two arguments are in hundredths of an ohm: the reference resistor, then the sensor at 0 degrees, `10000` for a PT100 and `100000` for a PT1000. Pick the filter by your mains: `MAX31865_FILTER_50HZ` in Europe, Asia and Africa, `MAX31865_FILTER_60HZ` in the Americas. A read takes about 78 ms with the first and 67 with the second.

The temperature is in hundredths of a degree. To print it without floating point:

```c
long t = rtd.temperature;

printf("%s%ld.%02ld C\n", (t < 0) ? "-" : "", labs(t) / 100, labs(t) % 100);
```

`temperature * 9 / 5 + 3200` gives hundredths of a degree Fahrenheit.

### Calibrating

The two resistances are where calibration goes. A sensor that reads 0.30 degrees high in ice water is 100.12 ohms at 0 degrees, not 100.00: give `10012`. A reading that is right at 0 degrees and off by a share of the temperature further up wants the reference resistor's real value, measured with a meter with the board unpowered.

### Smoothing

Version 1 had a function for it. One line does the same:

```c
smooth += (rtd.temperature - smooth) / 10;      /* int32_t smooth, a tenth of each change */
```

### Several chips

One handle and one chip select pin for each, and they can share the SPI:

```c
max31865_t boiler, outside;

max31865_init(&boiler, &hspi1, CS1_GPIO_Port, CS1_Pin, MAX31865_WIRES_3,
              MAX31865_FILTER_50HZ, 43000, 10000);
max31865_init(&outside, &hspi1, CS2_GPIO_Port, CS2_Pin, MAX31865_WIRES_4,
              MAX31865_FILTER_50HZ, 430000, 100000);   /* a PT1000 */
```

### Without waiting

`max31865_read()` waits about 78 ms, most of it the chip's own. `max31865_read_nb()` starts the same thing and returns at once, and `max31865_process()` moves it on from your main loop:

```c
max31865_read_nb(&rtd);

while (1)
{
    if (!max31865_process(&rtd))
    {
        if (max31865_wait(&rtd) == MAX31865_ERR_NONE)
        {
            show(rtd.temperature);
        }

        max31865_read_nb(&rtd);
    }

    /* The rest of your program. */
}
```

- `max31865_process()` returns at once: `true` while the job runs, `false` once it has ended
- `max31865_wait()` waits until it has ended, and returns how it ended. Called once `max31865_process()` has said `false`, it returns at once

It does not matter how often you call `max31865_process()`. A late call only makes the job end later, and keeps the bias on that much longer. Until the job has ended, every other call on that handle gets `MAX31865_ERR_BUSY`.

Two handles run their jobs side by side, even on one SPI: each moves a few bytes, and the chips do the waiting.

### With an RTOS

Set `OSAL_RTOS` in your `osal_config.h`:

| Value | For |
|---|---|
| `OSAL_RTOS_NONE` | Bare metal, no RTOS |
| `OSAL_RTOS_CMSIS_V1` | FreeRTOS through CMSIS-RTOS v1, `cmsis_os.h` |
| `OSAL_RTOS_CMSIS_V2` | FreeRTOS through CMSIS-RTOS v2, `cmsis_os2.h` |
| `OSAL_RTOS_THREADX` | ThreadX, `tx_api.h` |

`max31865_read()` then sleeps a tick at a time while the chip works, and your other threads run.

Start the RTOS first. With one set, call every function from a thread, `max31865_init()` included, and never from `main()` before the kernel starts. Use a handle from one thread only. Chips on one SPI are best read from one thread: the HAL refuses a second transfer while one runs, which you get as `MAX31865_ERR_SPI`, but two threads can both have their chip selected before either starts one.

---

## 🧰 API

| Function | What it does |
|---|---|
| `max31865_err_t max31865_init(max31865_t *handle, SPI_HandleTypeDef *hspi, GPIO_TypeDef *cs_port, uint16_t cs_pin, max31865_wires_t wires, max31865_filter_t filter, uint32_t rref, uint32_t r0)` | Set up one chip, and check that it answers |
| `max31865_err_t max31865_read(max31865_t *handle)` | Read the temperature into `temperature` |
| `max31865_err_t max31865_read_nb(max31865_t *handle)` | The same as a job: start it and return at once |
| `bool max31865_process(max31865_t *handle)` | Move the job on. `true` while it runs. Returns at once |
| `max31865_err_t max31865_wait(max31865_t *handle)` | Wait until the job has ended, and return how it ended |

What a `max31865_t` holds for you to read:

| Member | Is |
|---|---|
| `temperature` | Hundredths of a degree Celsius, from the last read that worked, 0 before |
| `fault` | The chip's fault bits, after `MAX31865_ERR_FAULT` |
| `result` | How the last read ended |

| Error | Means |
|---|---|
| `MAX31865_ERR_NONE` | Done, or from `max31865_read_nb()`, started |
| `MAX31865_ERR_INVALID` | A handle that is not set up, a value out of range, or the SPI not set up for the chip |
| `MAX31865_ERR_BUSY` | A `max31865_read_nb()` job still runs on this handle |
| `MAX31865_ERR_SPI` | The HAL refused a transfer, or timed it out |
| `MAX31865_ERR_NO_DEVICE` | The chip does not answer as one: not there, or wired wrong |
| `MAX31865_ERR_FAULT` | The chip saw a fault. `fault` says which |

| Fault bit | Means |
|---|---|
| `MAX31865_FAULT_HIGH` | Above 850 degrees: the sensor or one of its wires is open |
| `MAX31865_FAULT_LOW` | Below -200 degrees: the sensor or its wires are shorted |
| `MAX31865_FAULT_VOLTAGE` | A pin of the sensor is above the supply or below ground |

`max31865_init()` takes `rref` from 1 to 1000000, 10k ohms, and `r0` up to `rref`: a sensor above the reference at 0 degrees could not be read at room temperature. None of the functions may be called from an interrupt.

A `NULL` pointer is a bug in the calling code, so it is not returned as an error: `assert_param()` stops at it, the way the HAL does. That needs **Enable Full Assert** in CubeMX (Project Manager, Code Generator), which defines `USE_FULL_ASSERT`. Turn it on while developing, and a `NULL` lands in `assert_failed()` with the file and line. Without it, nothing checks.

---

## 🧪 Running the tests

The tests run on your PC, not on hardware. The HAL and osal are replaced by fakes, and the chip is made up: it answers on the SPI as the datasheet says, takes the longest time the datasheet gives for each conversion, and flags faults at its thresholds. It fails a test that starts a conversion before the bias has settled, reads a result before it is ready, or leaves the bias on. Every code from -200 to 850 degrees is read, for a PT100 and a PT1000, and checked against the equation solved in floating point. You need cmake and any C compiler, nothing else: [Unity](https://github.com/ThrowTheSwitch/Unity) is vendored into `test/unity/`, so there is nothing to install.

One command does everything:

```bash
python test/run_tests.py
```

It configures, builds and runs the suite, then tells you plainly whether it passed. The RTOS is osal's, with its own tests. Add `--clean` to start from an empty build folder.

If you prefer doing it by hand:

```bash
cmake -S test -B test/build
cmake --build test/build
ctest --test-dir test/build --output-on-failure
```

---

## ⬆️ Coming from version 1

Version 1 is kept as the release [v1.0.0](https://github.com/nimaltd/max31865/releases/tag/v1.0.0), for a project that stays on it.

| Was | Is now |
|---|---|
| `Max31865_t` | `max31865_t` |
| `Max31865_init(&h, &hspi, port, pin, 3, 50)`, and `_MAX31865_RREF` and `_MAX31865_RNOMINAL` in `MAX31865Conf.h` | `max31865_init(&h, &hspi, port, pin, MAX31865_WIRES_3, MAX31865_FILTER_50HZ, 43000, 10000)` |
| `Max31865_readTempC(&h, &t)`, a `bool` and a `float` | `max31865_read(&h)`, a `max31865_err_t`, then `h.temperature` in hundredths |
| `Max31865_readTempF(&h, &t)` | `h.temperature * 9 / 5 + 3200`, in hundredths |
| `Max31865_Filter(new, last, factor)` | One line, under [Smoothing](#smoothing) |
| `_MAX31865_USE_FREERTOS` | `OSAL_RTOS` in `osal_config.h` |

Check the SPI in CubeMX as well: version 1 worked with any setting, and with the wrong one read numbers that looked like temperatures. Version 2 refuses it.

Three faults of version 1 may have shaped your code: a shorted sensor read about -240 degrees with no error, a failed SPI transfer was read as a temperature, and at 50 Hz a read could come before the conversion had ended. The [changelog](CHANGELOG.md) lists all that is fixed.

---

## 🛠️ Troubleshooting

**`MAX31865_ERR_INVALID` from `max31865_init()`.** Look at the SPI in CubeMX first: **Clock Phase 2 Edge** and **Data Size 8 Bits**. Then the arguments: the resistances are in hundredths of an ohm, `43000` and not `430`.

**`MAX31865_ERR_NO_DEVICE`.** The chip did not give back what was written to it. Check the wiring, SDO to MISO and SDI to MOSI, the chip select pin, and the supply. Then the SPI clock: 5 MHz at most.

**`MAX31865_ERR_FAULT` with `MAX31865_FAULT_HIGH`.** The sensor is open, or one of its wires. On 3 wires, a jumper that is not set for 3 wires does the same.

**`MAX31865_ERR_FAULT` with `MAX31865_FAULT_LOW`.** The sensor or its wires are shorted, or the terminals hold it on the wrong pair.

**Readings that are off by a constant.** Calibrate the 0 degree resistance, see [Calibrating](#calibrating). A 2 wire sensor reads its wires too: 0.4 ohms of wire is one degree on a PT100.

**`MAX31865_FAULT_HIGH` with a sensor that is fine, or readings far off.** The reference resistor or the 0 degree resistance is the wrong one: a PT1000 given `10000` reads as above 850 degrees, and a 4.3k board given `43000` reads ten times low.

**`MAX31865_ERR_SPI`.** The HAL refused the transfer. Another transfer on the same SPI was running, from another thread or from an interrupt.

---

## 🤝 Contributing

Bug reports and pull requests are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md) for the style rules and how to run the tests. Nothing to sign, just open a pull request.

---

## 💖 Support

I write these libraries in my own time and give them away, because good tools should be easy to get. If this one saved you an afternoon, there are two things that genuinely help:

**⭐ Star the repo.** It costs you one click, it helps other engineers find the library, and it is the main reason I keep going.

**☕ [Buy me a coffee on Ko-fi](https://ko-fi.com/nimaltd).** Any amount is a real motivation to keep writing, documenting and maintaining this work.

[![GitHub](https://img.shields.io/badge/GitHub-Follow-black?style=for-the-badge&logo=github)](https://github.com/NimaLTD)
[![YouTube](https://img.shields.io/badge/YouTube-Subscribe-red?style=for-the-badge&logo=youtube)](https://youtube.com/@nimaltd)
[![Instagram](https://img.shields.io/badge/Instagram-Follow-purple?style=for-the-badge&logo=instagram)](https://instagram.com/github.nimaltd)
[![LinkedIn](https://img.shields.io/badge/LinkedIn-Connect-blue?style=for-the-badge&logo=linkedin)](https://linkedin.com/in/nimaltd)
[![Email](https://img.shields.io/badge/Email-Contact-red?style=for-the-badge&logo=gmail)](mailto:nima.askari@gmail.com)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-orange?style=for-the-badge&logo=ko-fi)](https://ko-fi.com/nimaltd)

---

## 📜 License

Apache License 2.0. See [LICENSE.md](LICENSE.md).

You are free to use this in commercial and closed source products. What the license asks in return is that you keep the copyright notice and pass along the [NOTICE](NOTICE) file, so the credit travels with the code.

The test folder vendors [Unity](https://github.com/ThrowTheSwitch/Unity) under its own MIT license, kept in [test/unity/LICENSE.txt](test/unity/LICENSE.txt). It is only used for testing and is not part of what you flash to a device.
