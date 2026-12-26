/**
 * @file        max31865.h
 * @brief       MAX31865 RTD to digital converter, for PT100 and PT1000 sensors.
 *
 * @author      Nima Askari (NimaLTD)
 * @website     https://nimaltd.com
 * @email       nima.askari@gmail.com
 * @github      https://www.github.com/nimaltd
 * @linkedin    https://www.linkedin.com/in/nimaltd
 * @youtube     https://www.youtube.com/@nimaltd
 * @instagram   https://instagram.com/github.nimaltd
 *
 * @copyright   (c) 2026 Nima Askari (NimaLTD)
 *              SPDX-License-Identifier: Apache-2.0
 *              See LICENSE.md in the project root for the full license text.
 */

#ifndef MAX31865_H
#define MAX31865_H

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <stdbool.h>
#include <stdint.h>

#include "main.h"
#include "max31865_version.h"

#ifdef __cplusplus
extern "C"
{
#endif

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

/* The bits of max31865_t's fault, after MAX31865_ERR_FAULT. */
#define MAX31865_FAULT_HIGH         0x80U   /**< Above 850 C: the RTD or its wire is open.     */
#define MAX31865_FAULT_LOW          0x40U   /**< Below -200 C: the RTD or its wires shorted.   */
#define MAX31865_FAULT_VOLTAGE      0x04U   /**< A pin above VDD or below ground.               */

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief How the RTD is wired to the chip.
 */
typedef enum
{
    MAX31865_WIRES_2 = 2, /**< Two wires, the jumpers of a 2 or 4 wire board.  */
    MAX31865_WIRES_3 = 3, /**< Three wires, the 3 wire jumper closed.          */
    MAX31865_WIRES_4 = 4, /**< Four wires.                                     */

} max31865_wires_t;

/*****************************************************************************************************/
/**
 * @brief The mains frequency the chip's filter takes out.
 */
typedef enum
{
    MAX31865_FILTER_50HZ = 50, /**< 50 Hz mains: Europe, Asia, Africa. A read takes 78 ms.  */
    MAX31865_FILTER_60HZ = 60, /**< 60 Hz mains: the Americas. A read takes 67 ms.         */

} max31865_filter_t;

/*****************************************************************************************************/
/**
 * @brief Error values returned by every function.
 */
typedef enum
{
    MAX31865_ERR_NONE      = 0, /**< Done: the temperature is new.                           */
    MAX31865_ERR_INVALID   = 1, /**< No init, a value out of range, or the SPI set up wrong. */
    MAX31865_ERR_BUSY      = 2, /**< The read goes on: call max31865_read_nb() again.        */
    MAX31865_ERR_SPI       = 3, /**< The HAL refused or timed out a transfer.                */
    MAX31865_ERR_NO_DEVICE = 4, /**< The chip does not answer as one.                        */
    MAX31865_ERR_FAULT     = 5, /**< The chip saw a fault. The bits are in fault.            */

} max31865_err_t;

/*****************************************************************************************************/
/**
 * @brief What the last read brought.
 */
typedef struct
{
    int32_t        temperature; /**< Hundredths of a degree Celsius: 2437 is 24.37.         */
    uint8_t        fault;       /**< The chip's fault bits, MAX31865_FAULT_, after a fault. */
    max31865_err_t result;      /**< How the last read ended. Not NONE, and temperature
                                     is still the one before.                               */

} max31865_data_t;

/*****************************************************************************************************/
/**
 * @brief What the library keeps for itself. Not yours to read or to change.
 */
typedef struct
{
    SPI_HandleTypeDef *hspi;    /**< The SPI, NULL until max31865_init() works.    */
    GPIO_TypeDef      *cs_port; /**< The port of the chip select pin.              */
    uint16_t          cs_pin;   /**< The chip select pin, a GPIO_PIN_ value.       */
    uint8_t           config;   /**< The configuration register between reads.     */
    uint8_t           step;     /**< Where the read is.                            */
    uint32_t          start;    /**< The HAL_GetTick() the step began at.          */
    uint32_t          rref;     /**< The reference resistor, hundredths of an ohm. */
    uint32_t          r0;       /**< The RTD at 0 C, hundredths of an ohm.         */

} max31865_priv_t;

/*****************************************************************************************************/
/**
 * @brief One chip. Declare one per chip and hand it to max31865_init().
 */
typedef struct
{
    max31865_data_t data; /**< What the last read brought, for you to read. */
    max31865_priv_t priv; /**< The library's own.                           */

} max31865_t;

/*
 * ****************************************************************************************************
 * Public function prototypes
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Set up one chip, and check that it answers.
 */
max31865_err_t max31865_init(max31865_t *handle, SPI_HandleTypeDef *hspi, GPIO_TypeDef *cs_port,
                             uint16_t cs_pin, max31865_wires_t wires, max31865_filter_t filter,
                             uint32_t rref, uint32_t r0);

/*****************************************************************************************************/
/**
 * @brief Read the temperature. Waits about 78 ms, or 67 with the 60 Hz filter.
 */
max31865_err_t max31865_read(max31865_t *handle);

/*****************************************************************************************************/
/**
 * @brief Read a step at a time: MAX31865_ERR_BUSY until it is done. Call it on every pass.
 */
max31865_err_t max31865_read_nb(max31865_t *handle);

#ifdef __cplusplus
}
#endif

#endif /* MAX31865_H */
