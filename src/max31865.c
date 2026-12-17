/**
 * @file        max31865.c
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

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include "max31865.h"
#include <string.h>
#include "osal.h"

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

/* Registers. The address has bit 7 set to write, and goes up by itself through
   a transfer of several bytes. */
#define MAX31865_REG_CONFIG         0x00U
#define MAX31865_REG_RTD            0x01U
#define MAX31865_REG_THRESHOLDS     0x03U
#define MAX31865_REG_FAULT          0x07U
#define MAX31865_REG_WRITE          0x80U

/* The configuration register. */
#define MAX31865_CONFIG_BIAS        0x80U
#define MAX31865_CONFIG_ONE_SHOT    0x20U
#define MAX31865_CONFIG_3_WIRE      0x10U
#define MAX31865_CONFIG_CLEAR       0x02U
#define MAX31865_CONFIG_50HZ        0x01U

/* The datasheet's longest times: the bias starting, and one conversion. */
#define MAX31865_BIAS_MS            10U
#define MAX31865_CONVERT_50HZ_MS    66U
#define MAX31865_CONVERT_60HZ_MS    55U

/* Five bytes at the slowest SPI clock take well under 1 ms. */
#define MAX31865_SPI_TIMEOUT_MS     10U

/* The most bytes a transfer moves after the address. */
#define MAX31865_MAX_BYTES          4U

/* The chip's code is 15 bits: the RTD's share of the reference resistor in 32768ths. */
#define MAX31865_FULL_SCALE         32768

/* A reference resistor above 10 kOhm is not one a MAX31865 board has, and keeps
   the sums in 64 bits. */
#define MAX31865_RREF_MAX           1000000U

/* A ratio of 1, the RTD at 0 C, in the 1e-7 steps the sums use. */
#define MAX31865_RATIO_ONE          INT64_C(10000000)

/* The range of a platinum RTD, in hundredths of a degree. */
#define MAX31865_COLDEST            (-20000)
#define MAX31865_HOTTEST            85000

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Where a read is.
 */
typedef enum
{
    MAX31865_STEP_IDLE    = 0, /**< No job.                                       */
    MAX31865_STEP_BIAS    = 1, /**< The bias is on, and settles.                  */
    MAX31865_STEP_CONVERT = 2, /**< The chip converts.                            */

} max31865_step_t;

/*
 * ****************************************************************************************************
 * Private function prototypes
 * ****************************************************************************************************
*/

static max31865_err_t max31865_transfer(const max31865_t *handle, uint8_t *tx, uint8_t *rx,
                                        uint16_t len);
static max31865_err_t max31865_read_reg(const max31865_t *handle, uint8_t reg, uint8_t *data,
                                        uint8_t len);
static max31865_err_t max31865_write_reg(const max31865_t *handle, uint8_t reg,
                                         const uint8_t *data, uint8_t len);
static max31865_err_t max31865_measure(max31865_t *handle, uint16_t *code);
static void           max31865_end(max31865_t *handle, max31865_err_t err);
static int64_t        max31865_ratio(int32_t celsius);
static uint16_t       max31865_code(const max31865_t *handle, int32_t celsius);
static int32_t        max31865_celsius(const max31865_t *handle, uint16_t code);

/*
 * ****************************************************************************************************
 * Public function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Set up one chip, and check that it answers. Not from an interrupt.
 *
 * @param[out] handle   The chip's handle.
 * @param[in]  hspi     An SPI CubeMX has set up: 8 bits, CPHA 2 Edge, 5 MHz at most.
 * @param[in]  cs_port  The port of the chip select pin, as GPIOA.
 * @param[in]  cs_pin   The chip select pin, as GPIO_PIN_4, a push pull output set high.
 * @param[in]  wires    MAX31865_WIRES_2, _3 or _4, as the RTD is wired.
 * @param[in]  filter   MAX31865_FILTER_50HZ or _60HZ, as the mains is.
 * @param[in]  rref     The reference resistor in hundredths of an ohm: 43000 for 430 Ohm.
 * @param[in]  r0       The RTD at 0 C in hundredths of an ohm: 10000 for a PT100.
 * @return MAX31865_ERR_NONE, or the MAX31865_ERR_ value that says what went wrong.
 */
max31865_err_t max31865_init(max31865_t *handle, SPI_HandleTypeDef *hspi, GPIO_TypeDef *cs_port,
                             uint16_t cs_pin, max31865_wires_t wires, max31865_filter_t filter,
                             uint32_t rref, uint32_t r0)
{
    max31865_err_t err = MAX31865_ERR_INVALID;
    uint32_t       high;
    uint32_t       low;
    uint8_t        thresholds[4];
    uint8_t        back[4];
    uint8_t        config;

    assert_param(handle != NULL);
    assert_param(hspi != NULL);
    assert_param(cs_port != NULL);

    /* Not set up until it has worked. */
    handle->hspi = NULL;

    /* Runs once. A check that fails breaks out to the one return at the end. */
    do
    {
        if ((wires != MAX31865_WIRES_2) && (wires != MAX31865_WIRES_3) &&
            (wires != MAX31865_WIRES_4))
        {
            break;
        }

        if ((filter != MAX31865_FILTER_50HZ) && (filter != MAX31865_FILTER_60HZ))
        {
            break;
        }

        /* An RTD above the reference at 0 C could not be read at room temperature.
           With r0 at least 1, that refuses a reference of 0 too. */
        if ((r0 == 0U) || (r0 > rref) || (rref > MAX31865_RREF_MAX))
        {
            break;
        }

        /* The chip takes SPI modes 1 and 3 only, and bytes. CubeMX's own choices are
           1 Edge and, on some families, 4 bits. */
        if ((hspi->Init.CLKPhase != SPI_PHASE_2EDGE) || (hspi->Init.DataSize != SPI_DATASIZE_8BIT))
        {
            break;
        }

        handle->hspi        = hspi;
        handle->cs_port     = cs_port;
        handle->cs_pin      = cs_pin;
        handle->rref        = rref;
        handle->r0          = r0;
        handle->step        = (uint8_t)MAX31865_STEP_IDLE;
        handle->temperature = 0;
        handle->fault       = 0U;
        handle->result      = MAX31865_ERR_NONE;
        handle->config      = ((wires == MAX31865_WIRES_3) ? MAX31865_CONFIG_3_WIRE : 0U) |
                              ((filter == MAX31865_FILTER_50HZ) ? MAX31865_CONFIG_50HZ : 0U);

        HAL_GPIO_WritePin(cs_port, cs_pin, GPIO_PIN_SET);

        /* The chip flags a code at or above the high threshold, and at or below
           the low one. Out past -200 and 850 C, an open RTD reads full scale and
           a short reads near 0, and both become faults. */
        high = (uint32_t)max31865_code(handle, MAX31865_HOTTEST) + 1U;
        high = (high > 0x7FFFU) ? 0x7FFFU : high;
        low  = (uint32_t)max31865_code(handle, MAX31865_COLDEST);
        low  = (low > 0U) ? (low - 1U) : 0U;

        /* The registers hold the code one bit up, as the RTD register does. */
        thresholds[0] = (uint8_t)(high >> 7);
        thresholds[1] = (uint8_t)(high << 1);
        thresholds[2] = (uint8_t)(low >> 7);
        thresholds[3] = (uint8_t)(low << 1);

        err = max31865_write_reg(handle, MAX31865_REG_THRESHOLDS, thresholds, 4U);
        if (err != MAX31865_ERR_NONE)
        {
            break;
        }

        /* Read back, they say whether a chip is there at all. */
        err = max31865_read_reg(handle, MAX31865_REG_THRESHOLDS, back, 4U);
        if (err != MAX31865_ERR_NONE)
        {
            break;
        }

        if (memcmp(thresholds, back, sizeof(back)) != 0)
        {
            err = MAX31865_ERR_NO_DEVICE;
            break;
        }

        /* Bias off, no conversions, and any fault from before cleared. */
        config = handle->config | MAX31865_CONFIG_CLEAR;
        err    = max31865_write_reg(handle, MAX31865_REG_CONFIG, &config, 1U);
    }
    while (false);

    if (err != MAX31865_ERR_NONE)
    {
        handle->hspi = NULL;
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Read the temperature, in about 78 ms, or 67 at 60 Hz. Not from an interrupt.
 *
 * @param[in,out] handle  Handle from max31865_init().
 * @return MAX31865_ERR_NONE, or the MAX31865_ERR_ value that says what went wrong.
 */
max31865_err_t max31865_read(max31865_t *handle)
{
    max31865_err_t err = max31865_read_nb(handle);

    /* Only a job this call started is waited for. One refused with BUSY is
       someone else's, and its result is not this call's. */
    if (err == MAX31865_ERR_NONE)
    {
        err = max31865_wait(handle);
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief max31865_read() as a job. Returns at once, and max31865_process() does the rest.
 *
 * @param[in,out] handle  Handle from max31865_init().
 * @return MAX31865_ERR_NONE once started, or the MAX31865_ERR_ value that says what went wrong.
 */
max31865_err_t max31865_read_nb(max31865_t *handle)
{
    max31865_err_t err = MAX31865_ERR_INVALID;
    uint8_t        config;

    assert_param(handle != NULL);

    /* Runs once. A check that fails breaks out to the one return at the end. */
    do
    {
        if (handle->hspi == NULL)
        {
            /* max31865_wait() reports it too. */
            handle->result = err;
            break;
        }

        if (handle->step != (uint8_t)MAX31865_STEP_IDLE)
        {
            err = MAX31865_ERR_BUSY;
            break;
        }

        /* Bias on, and the last read's faults cleared. The bias warms the RTD,
           so it is on only while a read runs. */
        config = handle->config | MAX31865_CONFIG_BIAS | MAX31865_CONFIG_CLEAR;
        err    = max31865_write_reg(handle, MAX31865_REG_CONFIG, &config, 1U);
        if (err != MAX31865_ERR_NONE)
        {
            handle->result = err;
            break;
        }

        handle->start = HAL_GetTick();
        handle->step  = (uint8_t)MAX31865_STEP_BIAS;
    }
    while (false);

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Move the job on and say whether it still runs. Returns at once. Not from an interrupt.
 *
 * @param[in,out] handle  Handle from max31865_init().
 * @return true while the job runs, false once it has ended or when none runs.
 */
bool max31865_process(max31865_t *handle)
{
    uint32_t       now = HAL_GetTick();
    max31865_err_t err;
    uint16_t       code = 0U;
    uint8_t        config;

    assert_param(handle != NULL);

    switch ((max31865_step_t)handle->step)
    {
        case MAX31865_STEP_BIAS:
            /* More ticks than the time, since two ticks 10 apart can be only
               9.001 ms apart. */
            if ((now - handle->start) > MAX31865_BIAS_MS)
            {
                /* The conversion starts as the chip select goes high. */
                config = handle->config | MAX31865_CONFIG_BIAS | MAX31865_CONFIG_ONE_SHOT;
                err    = max31865_write_reg(handle, MAX31865_REG_CONFIG, &config, 1U);
                if (err == MAX31865_ERR_NONE)
                {
                    handle->start = now;
                    handle->step  = (uint8_t)MAX31865_STEP_CONVERT;
                }
                else
                {
                    max31865_end(handle, err);
                }
            }
            break;

        case MAX31865_STEP_CONVERT:
            if ((now - handle->start) > (((handle->config & MAX31865_CONFIG_50HZ) != 0U) ?
                                             MAX31865_CONVERT_50HZ_MS : MAX31865_CONVERT_60HZ_MS))
            {
                max31865_end(handle, max31865_measure(handle, &code));

                if (handle->result == MAX31865_ERR_NONE)
                {
                    handle->temperature = max31865_celsius(handle, code);
                }
            }
            break;

        case MAX31865_STEP_IDLE:
        default:
            /* No job. */
            break;
    }

    return (handle->step != (uint8_t)MAX31865_STEP_IDLE);
}

/*****************************************************************************************************/
/**
 * @brief Wait until the job has ended, and say how it ended. Not from an interrupt.
 *
 * @param[in,out] handle  Handle from max31865_init().
 * @return How the last job ended, as max31865_read() would have returned it.
 */
max31865_err_t max31865_wait(max31865_t *handle)
{
    assert_param(handle != NULL);

    while (max31865_process(handle))
    {
        osal_pause();
    }

    return handle->result;
}

/*
 * ****************************************************************************************************
 * Private function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Move len bytes each way with the chip selected.
 *
 * @param[in]  handle  Handle with hspi, cs_port and cs_pin set.
 * @param[in]  tx      The bytes to send, the address first.
 * @param[out] rx      The bytes that come back, as many.
 * @param[in]  len     Bytes each way.
 * @return MAX31865_ERR_NONE, or MAX31865_ERR_SPI.
 */
static max31865_err_t max31865_transfer(const max31865_t *handle, uint8_t *tx, uint8_t *rx,
                                        uint16_t len)
{
    HAL_StatusTypeDef status;

    HAL_GPIO_WritePin(handle->cs_port, handle->cs_pin, GPIO_PIN_RESET);
    status = HAL_SPI_TransmitReceive(handle->hspi, tx, rx, len, MAX31865_SPI_TIMEOUT_MS);
    HAL_GPIO_WritePin(handle->cs_port, handle->cs_pin, GPIO_PIN_SET);

    return (status == HAL_OK) ? MAX31865_ERR_NONE : MAX31865_ERR_SPI;
}

/*****************************************************************************************************/
/**
 * @brief Read len registers from reg on.
 *
 * @param[in]  handle  Handle with hspi, cs_port and cs_pin set.
 * @param[in]  reg     The first register.
 * @param[out] data    What they hold.
 * @param[in]  len     How many, up to MAX31865_MAX_BYTES.
 * @return MAX31865_ERR_NONE, or MAX31865_ERR_SPI.
 */
static max31865_err_t max31865_read_reg(const max31865_t *handle, uint8_t reg, uint8_t *data,
                                        uint8_t len)
{
    /* Zeros go out while the chip answers. */
    uint8_t        tx[1U + MAX31865_MAX_BYTES] = { 0 };
    uint8_t        rx[1U + MAX31865_MAX_BYTES] = { 0 };
    max31865_err_t err;

    tx[0] = reg;
    err   = max31865_transfer(handle, tx, rx, 1U + len);
    (void)memcpy(data, &rx[1], len);

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Write len registers from reg on.
 *
 * @param[in] handle  Handle with hspi, cs_port and cs_pin set.
 * @param[in] reg     The first register.
 * @param[in] data    What they get.
 * @param[in] len     How many, up to MAX31865_MAX_BYTES.
 * @return MAX31865_ERR_NONE, or MAX31865_ERR_SPI.
 */
static max31865_err_t max31865_write_reg(const max31865_t *handle, uint8_t reg,
                                         const uint8_t *data, uint8_t len)
{
    uint8_t tx[1U + MAX31865_MAX_BYTES] = { 0 };
    uint8_t rx[1U + MAX31865_MAX_BYTES] = { 0 };

    tx[0] = reg | MAX31865_REG_WRITE;
    (void)memcpy(&tx[1], data, len);

    return max31865_transfer(handle, tx, rx, 1U + len);
}

/*****************************************************************************************************/
/**
 * @brief Read the code of the conversion that has ended, and the fault bits with it.
 *
 * @param[in,out] handle  Handle from max31865_init(). Its fault is set on a fault.
 * @param[out]    code    The 15 bit code.
 * @return MAX31865_ERR_NONE, MAX31865_ERR_FAULT, or MAX31865_ERR_SPI.
 */
static max31865_err_t max31865_measure(max31865_t *handle, uint16_t *code)
{
    uint8_t        rtd[2];
    max31865_err_t err = max31865_read_reg(handle, MAX31865_REG_RTD, rtd, 2U);

    *code = (uint16_t)(((uint16_t)rtd[0] << 7) | ((uint16_t)rtd[1] >> 1));

    /* Bit 0 says the chip saw a fault. Which one, its own register says. */
    if ((err == MAX31865_ERR_NONE) && ((rtd[1] & 0x01U) != 0U))
    {
        err = max31865_read_reg(handle, MAX31865_REG_FAULT, &handle->fault, 1U);
        if (err == MAX31865_ERR_NONE)
        {
            err = MAX31865_ERR_FAULT;
        }
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief End the job: bias off, and the result kept.
 *
 * @param[in,out] handle  Handle from max31865_init().
 * @param[in]     err     How the job went.
 */
static void max31865_end(max31865_t *handle, max31865_err_t err)
{
    /* Off however the read went, since it warms the RTD. A failed write is the
       result only when nothing went wrong before it. */
    max31865_err_t off = max31865_write_reg(handle, MAX31865_REG_CONFIG, &handle->config, 1U);

    handle->result = (err != MAX31865_ERR_NONE) ? err : off;
    handle->step   = (uint8_t)MAX31865_STEP_IDLE;
}

/*****************************************************************************************************/
/**
 * @brief The resistance of a platinum RTD at a temperature, over its resistance at 0 C.
 *
 * @param[in] celsius  Hundredths of a degree, -20000 to 85000.
 * @return The ratio in 1e-7 steps: 13850550 at 100 C.
 */
static int64_t max31865_ratio(int32_t celsius)
{
    /* IEC 60751: R/R0 = 1 + A t + B t^2, and below 0 C also + C (t - 100) t^3,
       with A = 3.9083e-3, B = -5.775e-7, C = -4.183e-12 and t in degrees. Here
       t is in hundredths, so each term is scaled to stay whole and in 64 bits. */
    int64_t t     = celsius;
    int64_t ratio = MAX31865_RATIO_ONE + ((INT64_C(39083) * t) / 100) -
                    ((INT64_C(5775) * t * t) / INT64_C(10000000));

    if (t < 0)
    {
        ratio -= (INT64_C(4183) * (((t - 10000) * t * t * t) / INT64_C(1000000))) /
                 INT64_C(10000000000);
    }

    return ratio;
}

/*****************************************************************************************************/
/**
 * @brief The code the chip gives at a temperature.
 *
 * @param[in] handle   Handle with rref and r0 set.
 * @param[in] celsius  Hundredths of a degree, -20000 to 85000.
 * @return The code, which may be above the 15 bits a reading has.
 */
static uint16_t max31865_code(const max31865_t *handle, int32_t celsius)
{
    int64_t code = (max31865_ratio(celsius) * (int64_t)handle->r0 * MAX31865_FULL_SCALE) /
                   ((int64_t)handle->rref * MAX31865_RATIO_ONE);

    return (code > 0xFFFF) ? 0xFFFFU : (uint16_t)code;
}

/*****************************************************************************************************/
/**
 * @brief The temperature a code stands for, to the nearest hundredth of a degree.
 *
 * @param[in] handle  Handle with rref and r0 set.
 * @param[in] code    The 15 bit code.
 * @return Hundredths of a degree Celsius, -20000 to 85000.
 */
static int32_t max31865_celsius(const max31865_t *handle, uint16_t code)
{
    int64_t measured = ((int64_t)code * (int64_t)handle->rref * MAX31865_RATIO_ONE) /
                       ((int64_t)handle->r0 * MAX31865_FULL_SCALE);
    int32_t low      = MAX31865_COLDEST;
    int32_t high     = MAX31865_HOTTEST;
    int32_t mid;

    /* The ratio only grows with the temperature, so halving the range 17 times
       finds the hundredth whose ratio is at or below the reading, and the one
       above it. Past either end, the end. */
    if (measured <= max31865_ratio(low))
    {
        high = low;
    }
    else if (measured >= max31865_ratio(high))
    {
        low = high;
    }
    else
    {
        while ((high - low) > 1)
        {
            mid = low + ((high - low) / 2);

            if (max31865_ratio(mid) <= measured)
            {
                low = mid;
            }
            else
            {
                high = mid;
            }
        }
    }

    /* The nearer of the two. */
    return ((measured - max31865_ratio(low)) <= (max31865_ratio(high) - measured)) ? low : high;
}
