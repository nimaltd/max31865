# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [2.0.0] - 2026-12-17

Written anew, from the datasheet and IEC 60751. The [README](README.md) lists
every old call with its new one, under "Coming from version 1".

### Changed

- **No floating point.** The temperature comes from the resistance by the
  Callendar-Van Dusen equation of IEC 60751, above and below 0 degrees, solved in
  whole numbers to the nearest hundredth of a degree. Nothing needs the maths
  library or a floating point unit.
- **The reference resistor and the RTD's 0 degree resistance are arguments** of
  `max31865_init()`, in hundredths of an ohm, so chips with other boards or
  sensors can share a program, and each can be calibrated. `MAX31865Conf.h` is
  gone.
- **An open or shorted RTD is an error.** `max31865_init()` sets the chip's fault
  thresholds just past -200 and 850 degrees, and a read past them returns
  `MAX31865_ERR_FAULT`, with the chip's fault bits.
- **`max31865_init()` checks that the chip answers**, and that the SPI is set up
  for it: CPHA 2 Edge and 8 bits.
- **`max31865_read_nb()` reads a step at a time**: called on every pass of the
  loop, it returns `MAX31865_ERR_BUSY` until the read is done, then the result,
  and the call after starts the next read. `max31865_read()` waits through
  osal, so with an RTOS the other threads run. The RTOS is set in `osal_config.h`.
- The temperature is a whole number in hundredths of a degree Celsius,
  `temperature`, and not a `float`.
- Errors are a `max31865_err_t`, not a `bool`: a failed transfer, a missing chip
  and a fault are told apart.
- **What the handle holds is in groups**: the last reading in `data`, so
  `rtd.data.temperature`, and what the library keeps for itself in `priv`.
- The licence is Apache 2.0. It was GPL 3, or a commercial licence.

### Fixed

- **A shorted RTD read as about -240 degrees, with no error.** The low fault
  threshold was left at 0, where the chip starts, and a short with any wire in
  it reads a little above that.
- **A read at 50 Hz could come before the conversion ended**, and give the one
  before. It waited 65 ms, and the datasheet gives up to 66.
- **A failed SPI transfer was read as a temperature.** The HAL's answer was never
  looked at.
- `Max31865_init()` waited 100 ms for nothing.

### Removed

- `Max31865_readTempF()`. `temperature * 9 / 5 + 3200` gives hundredths of a
  degree Fahrenheit.
- `Max31865_Filter()`. The README shows the same smoothing in one line.

Version 1 was based on [Adafruit_MAX31865](https://github.com/adafruit/Adafruit_MAX31865).
