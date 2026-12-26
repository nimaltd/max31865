/**
 * @file        test_max31865.c
 * @brief       Host unit tests for max31865, over a chip, an SPI and a pin the tests make up.
 *
 * @author      Nima Askari (NimaLTD)
 * @website     https://nimaltd.com
 * @email       nima.askari@gmail.com
 * @github      https://www.github.com/nimaltd
 *
 * @copyright   (c) 2026 Nima Askari (NimaLTD)
 *              SPDX-License-Identifier: Apache-2.0
 *              See LICENSE.md in the project root for the full license text.
 *
 * @note        Time is kept in us, and every HAL_GetTick() takes 1 us of it. The
 *              chip answers over SPI as the datasheet has it: registers whose
 *              address goes up through a transfer, a configuration register
 *              whose 1-shot and clear bits clear themselves, a conversion that
 *              starts as chip select goes high and ends 55 or 66 ms later, the
 *              longest the datasheet gives, and fault bits set at or past the
 *              thresholds. It counts what breaks a rule: a conversion started
 *              less than 10 ms after the bias, a result read before it is
 *              ready, a transfer without chip select, and tearDown() fails the
 *              test for any of them, and for a bias left on. osal_pause() sleeps
 *              to the next ms, as an RTOS wakes at its next tick, or does
 *              nothing where a test says bare metal.
 */

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <math.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "max31865.h"
#include "osal.h"
#include "unity.h"

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

#define MS                  1000U
#define NULL_CALLS          5
#define NEVER               UINT64_MAX

/* PT100 with the 430 Ohm reference of most boards, in hundredths of an ohm. */
#define RREF_PT100          43000U
#define R0_PT100            10000U

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief The chip at the other end of the SPI.
 */
typedef struct
{
    bool     present;    /**< Answers at all. Without it every byte reads line.     */
    uint8_t  line;       /**< What the data line reads with no chip on it.         */
    uint8_t  reg[8];     /**< Its registers, by address.                           */
    bool     selected;   /**< Chip select is low.                                  */
    uint32_t corrupt;    /**< A byte of the next transfers to flip a bit in, or 0. */
    uint8_t  address;    /**< The register the next byte goes to.                  */
    bool     writing;    /**< This transfer writes.                                */
    uint32_t bytes;      /**< Bytes into this transfer.                            */
    bool     one_shot;   /**< A 1-shot was written, to start at chip select high.  */
    uint64_t bias_on;    /**< When the bias went on, or NEVER while it is off.     */
    bool     converting; /**< A conversion runs.                                   */
    uint64_t ready;      /**< When it ends.                                        */
    uint16_t pending;    /**< The code it gives.                                   */
    double   celsius;    /**< The temperature of the RTD.                          */
    int32_t  forced;     /**< A code to give in place of the RTD's, or -1.         */
    uint8_t  voltage;    /**< A fault bit to raise with the next conversion.       */
    double   rref;       /**< The real reference, in ohms.                         */
    double   r0;         /**< The real RTD at 0 C, in ohms.                        */

} chip_t;

/*
 * ****************************************************************************************************
 * Global variables
 * ****************************************************************************************************
*/

static max31865_t        rtd;
static SPI_HandleTypeDef hspi;
static GPIO_TypeDef      port;
static chip_t            chip;

static uint64_t now;
static bool     rtos;
static uint32_t pauses;
static uint32_t transfers;
static uint32_t fail_transfer;
static uint32_t conversions;

static uint32_t early_reads;
static uint32_t unsettled;
static uint32_t unselected;
static bool     bias_may_stay;

static uint32_t asserts;
static bool     assert_expected;
static jmp_buf  assert_jump;

/*
 * ****************************************************************************************************
 * The RTD
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief R/R0 of a platinum RTD, IEC 60751, in doubles.
 */
static double cvd(double celsius)
{
    double ratio = 1.0 + (3.9083e-3 * celsius) - (5.775e-7 * celsius * celsius);

    if (celsius < 0.0)
    {
        ratio -= 4.183e-12 * (celsius - 100.0) * celsius * celsius * celsius;
    }

    return ratio;
}

/*****************************************************************************************************/
/**
 * @brief The code at a temperature, unrounded, for a reference and an R0 in ohms.
 */
static double code_at(double celsius, double rref, double r0)
{
    return cvd(celsius) * r0 / rref * 32768.0;
}

/*****************************************************************************************************/
/**
 * @brief The temperature a code stands for with the handle's rref and r0, in hundredths.
 */
static int32_t exact(uint16_t code)
{
    double ratio = (double)code * ((double)rtd.priv.rref / 100.0) / 32768.0 /
                   ((double)rtd.priv.r0 / 100.0);
    double low   = -200.0;
    double high  = 850.0;
    int    i;

    for (i = 0; i < 100; i++)
    {
        double mid = (low + high) / 2.0;

        if (cvd(mid) <= ratio)
        {
            low = mid;
        }
        else
        {
            high = mid;
        }
    }

    return (int32_t)lround(low * 100.0);
}

/*****************************************************************************************************/
/**
 * @brief Whether a code's temperature lies within 0.05 hundredth of a half, where rounding may go
 *        either way.
 */
static bool near_half(uint16_t code)
{
    double ratio = (double)code * ((double)rtd.priv.rref / 100.0) / 32768.0 /
                   ((double)rtd.priv.r0 / 100.0);
    double low   = -200.0;
    double high  = 850.0;
    double hundredths;
    int    i;

    for (i = 0; i < 100; i++)
    {
        double mid = (low + high) / 2.0;

        if (cvd(mid) <= ratio)
        {
            low = mid;
        }
        else
        {
            high = mid;
        }
    }

    hundredths = low * 100.0;

    return fabs((hundredths - floor(hundredths)) - 0.5) < 0.05;
}

/*
 * ****************************************************************************************************
 * The chip
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief End a conversion that has had its time: its code, and the faults it sees.
 */
static void chip_finish(void)
{
    if (chip.converting && (now >= chip.ready))
    {
        uint16_t high = (uint16_t)(((chip.reg[3] << 8) | chip.reg[4]) >> 1);
        uint16_t low  = (uint16_t)(((chip.reg[5] << 8) | chip.reg[6]) >> 1);

        chip.converting = false;

        if (chip.pending >= high)
        {
            chip.reg[7] |= 0x80U;
        }

        if (chip.pending <= low)
        {
            chip.reg[7] |= 0x40U;
        }

        chip.reg[7] |= chip.voltage;
        chip.voltage = 0U;
        chip.reg[1]  = (uint8_t)(chip.pending >> 7);
        chip.reg[2]  = (uint8_t)((chip.pending << 1) | ((chip.reg[7] != 0U) ? 1U : 0U));
    }
}

/*****************************************************************************************************/
/**
 * @brief Take a byte for a register.
 */
static void chip_write(uint8_t address, uint8_t value)
{
    if (address == 0U)
    {
        bool bias = (value & 0x80U) != 0U;

        if (bias && (chip.bias_on == NEVER))
        {
            chip.bias_on = now;
        }
        else if (!bias)
        {
            chip.bias_on = NEVER;
        }
        else
        {
            /* Stays on. */
        }

        /* Clear wants 1-shot and the fault detection bits at 0. */
        if (((value & 0x02U) != 0U) && ((value & 0x2CU) == 0U))
        {
            chip.reg[7] = 0U;
        }

        chip.one_shot = (value & 0x20U) != 0U;
        chip.reg[0]   = value & (uint8_t)~0x22U;
    }
    else if ((address >= 3U) && (address <= 6U))
    {
        chip.reg[address] = value;
    }
    else
    {
        /* Read only. */
    }
}

/*
 * ****************************************************************************************************
 * The HAL, osal and the asserts, as the library sees them
 * ****************************************************************************************************
*/

void assert_failed(uint8_t *file, uint32_t line)
{
    (void)file;
    (void)line;

    asserts++;

    if (!assert_expected)
    {
        TEST_FAIL_MESSAGE("assert_param failed");
    }

    longjmp(assert_jump, 1);
}

uint32_t HAL_GetTick(void)
{
    now++;
    return (uint32_t)(now / MS);
}

void HAL_Delay(uint32_t Delay)
{
    now += (uint64_t)Delay * MS;
}

void osal_pause(void)
{
    pauses++;

    if (rtos)
    {
        now = ((now / MS) + 1U) * MS;
    }
}

void HAL_GPIO_WritePin(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin, GPIO_PinState PinState)
{
    TEST_ASSERT_EQUAL_PTR(&port, GPIOx);
    TEST_ASSERT_EQUAL_UINT16(GPIO_PIN_4, GPIO_Pin);

    if (PinState == GPIO_PIN_RESET)
    {
        /* Only a falling edge starts a transfer afresh. */
        if (!chip.selected)
        {
            chip.bytes = 0U;
        }

        chip.selected = true;
    }
    else
    {
        /* A 1-shot starts as chip select goes high, from the bias as it is. */
        if (chip.selected && chip.one_shot)
        {
            chip.one_shot = false;

            if ((chip.bias_on == NEVER) || ((now - chip.bias_on) < (10U * MS)))
            {
                unsettled++;
            }

            if (chip.forced >= 0)
            {
                chip.pending = (uint16_t)chip.forced;
            }
            else
            {
                double code = round(code_at(chip.celsius, chip.rref, chip.r0));

                chip.pending = (uint16_t)((code > 32767.0) ? 32767.0 : ((code < 0.0) ? 0.0 : code));
            }

            chip.converting = true;
            chip.ready      = now + (((chip.reg[0] & 0x01U) != 0U) ? 66U * MS : 55U * MS);
            conversions++;
        }

        chip.selected = false;
    }
}

HAL_StatusTypeDef HAL_SPI_TransmitReceive(SPI_HandleTypeDef *hspi_, uint8_t *pTxData,
                                          uint8_t *pRxData, uint16_t Size, uint32_t Timeout)
{
    HAL_StatusTypeDef status = HAL_OK;
    bool              early  = false;
    uint16_t          i;

    TEST_ASSERT_EQUAL_PTR(&hspi, hspi_);
    TEST_ASSERT_TRUE(Timeout > 0U);

    transfers++;

    /* 1 MHz, 8 us a byte. */
    now += 8U * (uint64_t)Size;
    chip_finish();

    if (!chip.selected)
    {
        unselected++;
    }

    if (transfers == fail_transfer)
    {
        status = HAL_ERROR;
    }
    else
    {
        for (i = 0U; i < Size; i++)
        {
            if (!chip.present)
            {
                pRxData[i] = chip.line;
            }
            else if (chip.bytes == 0U)
            {
                chip.address = pTxData[i] & 0x7FU;
                chip.writing = (pTxData[i] & 0x80U) != 0U;
                pRxData[i]   = 0x00U;
            }
            else
            {
                if (chip.writing)
                {
                    chip_write(chip.address, pTxData[i]);
                    pRxData[i] = 0x00U;
                }
                else
                {
                    if (((chip.address == 1U) || (chip.address == 2U)) && chip.converting)
                    {
                        early = true;
                    }

                    pRxData[i] = chip.reg[chip.address];

                    /* A bit lost on the line, as a clock too fast for the wires gives. */
                    if (chip.bytes == chip.corrupt)
                    {
                        pRxData[i] ^= 0x10U;
                    }
                }

                chip.address = (uint8_t)((chip.address + 1U) & 0x07U);
            }

            chip.bytes++;
        }
    }

    if (early)
    {
        early_reads++;
    }

    return status;
}

/*
 * ****************************************************************************************************
 * Helpers
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Set the chip's real values, and set it up with the same ones.
 */
static void init_with(max31865_wires_t wires, max31865_filter_t filter, uint32_t rref, uint32_t r0)
{
    chip.rref = (double)rref / 100.0;
    chip.r0   = (double)r0 / 100.0;
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE,
                      max31865_init(&rtd, &hspi, &port, GPIO_PIN_4, wires, filter, rref, r0));
}

/*****************************************************************************************************/
/**
 * @brief A PT100 on 3 wires, at 50 Hz.
 */
static void init_pt100(void)
{
    init_with(MAX31865_WIRES_3, MAX31865_FILTER_50HZ, RREF_PT100, R0_PT100);
}

/*****************************************************************************************************/
/**
 * @brief The code the chip gives at a temperature, for the test to check the result against.
 */
static uint16_t code_now(double celsius)
{
    return (uint16_t)round(code_at(celsius, chip.rref, chip.r0));
}

/*****************************************************************************************************/
/**
 * @brief The 15 bit code a threshold register pair holds.
 */
static uint16_t threshold(uint8_t address)
{
    return (uint16_t)(((chip.reg[address] << 8) | chip.reg[address + 1U]) >> 1);
}

/*****************************************************************************************************/
/**
 * @brief Run a test body once with an RTOS and once bare metal, from a fresh model each time.
 */
static void both(void (*body)(void))
{
    rtos = true;
    body();
    tearDown();

    setUp();
    rtos = false;
    body();
}

/*
 * ****************************************************************************************************
 * Unity
 * ****************************************************************************************************
*/

void setUp(void)
{
    /* What a handle on the stack holds before init. */
    memset(&rtd, 0xA5, sizeof(rtd));
    memset(&chip, 0, sizeof(chip));

    hspi.Init.CLKPhase = SPI_PHASE_2EDGE;
    hspi.Init.DataSize = SPI_DATASIZE_8BIT;

    chip.present = true;
    chip.line    = 0xFFU;
    chip.bias_on = NEVER;

    /* CubeMX starts an output low, so the chip is selected from power up, and
       setting the SPI up may have clocked a bit in. */
    chip.selected = true;
    chip.bytes    = 1U;
    chip.forced  = -1;
    chip.celsius = 24.37;
    chip.reg[3]  = 0xFFU;
    chip.reg[4]  = 0xFFU;

    now             = 5000U * MS;
    rtos            = true;
    pauses          = 0U;
    transfers       = 0U;
    fail_transfer   = 0U;
    conversions     = 0U;
    early_reads     = 0U;
    unsettled       = 0U;
    unselected      = 0U;
    bias_may_stay   = false;
    asserts         = 0U;
    assert_expected = false;
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0U, early_reads, "a result was read before it was ready");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0U, unsettled, "a conversion started on an unsettled bias");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0U, unselected, "a transfer without chip select");
    TEST_ASSERT_FALSE_MESSAGE(chip.selected, "chip select left low");

    if (!bias_may_stay)
    {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0U, chip.reg[0] & 0x80U, "the bias was left on");
    }
}

/*
 * ****************************************************************************************************
 * Tests
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief init writes the configuration and thresholds at -200 and 850 C, and leaves the bias off.
 */
static void test_init_sets_the_chip_up(void)
{
    init_pt100();

    TEST_ASSERT_EQUAL_PTR(&hspi, rtd.priv.hspi);
    TEST_ASSERT_EQUAL_HEX8(0x11U, chip.reg[0]);
    TEST_ASSERT_EQUAL_UINT32(0U, conversions);
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, rtd.data.result);
    TEST_ASSERT_EQUAL_INT32(0, rtd.data.temperature);
    TEST_ASSERT_EQUAL_HEX8(0U, rtd.data.fault);

    /* Floor of the code at 850 C, plus one, as the chip flags a code at or above
       it. The low one is a code below -200 C's. */
    TEST_ASSERT_EQUAL_UINT16((uint16_t)floor(code_at(850.0, 430.0, 100.0)) + 1U, threshold(3U));
    TEST_ASSERT_EQUAL_UINT16((uint16_t)floor(code_at(-200.0, 430.0, 100.0)) - 1U, threshold(5U));

    /* The thresholds, their read back, the configuration. */
    TEST_ASSERT_EQUAL_UINT32(3U, transfers);
}

/*****************************************************************************************************/
/**
 * @brief 2 and 4 wires share a setting, and 60 Hz is the filter bit at 0.
 */
static void test_init_wires_and_filter(void)
{
    init_with(MAX31865_WIRES_2, MAX31865_FILTER_60HZ, RREF_PT100, R0_PT100);
    TEST_ASSERT_EQUAL_HEX8(0x00U, chip.reg[0]);

    init_with(MAX31865_WIRES_4, MAX31865_FILTER_50HZ, RREF_PT100, R0_PT100);
    TEST_ASSERT_EQUAL_HEX8(0x01U, chip.reg[0]);

    init_with(MAX31865_WIRES_3, MAX31865_FILTER_60HZ, RREF_PT100, R0_PT100);
    TEST_ASSERT_EQUAL_HEX8(0x10U, chip.reg[0]);
}

/*****************************************************************************************************/
/**
 * @brief Values out of range, and an SPI set up wrong, are refused before any transfer.
 */
static void test_init_refuses_what_cannot_work(void)
{
    static const struct
    {
        int      wires;
        int      filter;
        uint32_t rref;
        uint32_t r0;

    } cases[] = {
        { 1, 50, 43000U, 10000U },   { 5, 50, 43000U, 10000U },   { 3, 0, 43000U, 10000U },
        { 3, 55, 43000U, 10000U },   { 3, 50, 0U, 10000U },       { 3, 50, 1000001U, 10000U },
        { 3, 50, 43000U, 0U },       { 3, 50, 43000U, 43001U },
    };
    size_t i;

    for (i = 0U; i < (sizeof(cases) / sizeof(cases[0])); i++)
    {
        rtd.priv.hspi = &hspi;
        TEST_ASSERT_EQUAL(MAX31865_ERR_INVALID,
                          max31865_init(&rtd, &hspi, &port, GPIO_PIN_4,
                                        (max31865_wires_t)cases[i].wires,
                                        (max31865_filter_t)cases[i].filter, cases[i].rref,
                                        cases[i].r0));
        TEST_ASSERT_NULL(rtd.priv.hspi);
    }

    /* The widest that works: a reference of 10 kOhm, and an RTD equal to it. */
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_init(&rtd, &hspi, &port, GPIO_PIN_4,
                                                       MAX31865_WIRES_2, MAX31865_FILTER_50HZ,
                                                       1000000U, 1000000U));
    transfers = 0U;

    /* CubeMX's own choices: 1 Edge, and 4 bits on some families. */
    hspi.Init.CLKPhase = SPI_PHASE_1EDGE;
    TEST_ASSERT_EQUAL(MAX31865_ERR_INVALID,
                      max31865_init(&rtd, &hspi, &port, GPIO_PIN_4, MAX31865_WIRES_3,
                                    MAX31865_FILTER_50HZ, RREF_PT100, R0_PT100));
    hspi.Init.CLKPhase = SPI_PHASE_2EDGE;
    hspi.Init.DataSize = SPI_DATASIZE_4BIT;
    TEST_ASSERT_EQUAL(MAX31865_ERR_INVALID,
                      max31865_init(&rtd, &hspi, &port, GPIO_PIN_4, MAX31865_WIRES_3,
                                    MAX31865_FILTER_50HZ, RREF_PT100, R0_PT100));
    TEST_ASSERT_EQUAL_UINT32(0U, transfers);

    /* A handle that is not set up does nothing, and says so. */
    TEST_ASSERT_EQUAL(MAX31865_ERR_INVALID, max31865_read(&rtd));
    TEST_ASSERT_EQUAL(MAX31865_ERR_INVALID, max31865_read_nb(&rtd));
    TEST_ASSERT_EQUAL_UINT32(0U, transfers);
}

/*****************************************************************************************************/
/**
 * @brief No chip on the SPI is NO_DEVICE, and the handle stays unusable.
 */
static void test_init_finds_no_chip(void)
{
    chip.present = false;
    TEST_ASSERT_EQUAL(MAX31865_ERR_NO_DEVICE,
                      max31865_init(&rtd, &hspi, &port, GPIO_PIN_4, MAX31865_WIRES_3,
                                    MAX31865_FILTER_50HZ, RREF_PT100, R0_PT100));
    TEST_ASSERT_NULL(rtd.priv.hspi);
    TEST_ASSERT_EQUAL(MAX31865_ERR_INVALID, max31865_read(&rtd));

    /* A data line pulled low reads zeros, and is no chip either. */
    chip.line = 0x00U;
    TEST_ASSERT_EQUAL(MAX31865_ERR_NO_DEVICE,
                      max31865_init(&rtd, &hspi, &port, GPIO_PIN_4, MAX31865_WIRES_3,
                                    MAX31865_FILTER_50HZ, RREF_PT100, R0_PT100));
    TEST_ASSERT_NULL(rtd.priv.hspi);
}

/*****************************************************************************************************/
/**
 * @brief Each of init's transfers that fails is SPI, and the handle stays unusable.
 */
static void test_init_reports_a_failed_transfer(void)
{
    uint32_t fail;

    for (fail = 1U; fail <= 3U; fail++)
    {
        transfers     = 0U;
        fail_transfer = fail;
        rtd.priv.hspi = &hspi;
        TEST_ASSERT_EQUAL(MAX31865_ERR_SPI,
                          max31865_init(&rtd, &hspi, &port, GPIO_PIN_4, MAX31865_WIRES_3,
                                        MAX31865_FILTER_50HZ, RREF_PT100, R0_PT100));
        TEST_ASSERT_NULL(rtd.priv.hspi);
        TEST_ASSERT_EQUAL_UINT32(fail, transfers);
    }
}

/*****************************************************************************************************/
/**
 * @brief A read at 50 Hz: right, in the time the chip needs, and the bias off after.
 */
static void reads_at_50hz(void)
{
    uint64_t began;

    init_pt100();
    began = now;

    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, rtd.data.result);
    TEST_ASSERT_INT32_WITHIN(1, exact(code_now(24.37)), rtd.data.temperature);
    TEST_ASSERT_INT32_WITHIN(3, 2437, rtd.data.temperature);
    TEST_ASSERT_EQUAL_UINT32(1U, conversions);

    /* 10 ms of bias and 66 of conversion, rounded up to whole ticks. */
    TEST_ASSERT_TRUE((now - began) >= (76U * MS));
    TEST_ASSERT_TRUE((now - began) <= (79U * MS));
    TEST_ASSERT_TRUE(pauses > 0U);
}

static void test_reads_at_50hz(void)
{
    both(reads_at_50hz);
}

/*****************************************************************************************************/
/**
 * @brief A read at 60 Hz waits 55 ms for the conversion, not 66.
 */
static void reads_at_60hz(void)
{
    uint64_t began;

    init_with(MAX31865_WIRES_3, MAX31865_FILTER_60HZ, RREF_PT100, R0_PT100);
    chip.celsius = -40.0;
    began        = now;

    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));
    TEST_ASSERT_INT32_WITHIN(1, exact(code_now(-40.0)), rtd.data.temperature);
    TEST_ASSERT_INT32_WITHIN(3, -4000, rtd.data.temperature);
    TEST_ASSERT_TRUE((now - began) >= (65U * MS));
    TEST_ASSERT_TRUE((now - began) <= (68U * MS));
}

static void test_reads_at_60hz(void)
{
    both(reads_at_60hz);
}

/*****************************************************************************************************/
/**
 * @brief Every code between the thresholds gives the temperature to the nearest hundredth.
 */
static void every_code(uint32_t rref, uint32_t r0)
{
    uint16_t high;
    uint16_t low;
    uint16_t code;

    init_with(MAX31865_WIRES_4, MAX31865_FILTER_60HZ, rref, r0);
    high = threshold(3U);
    low  = threshold(5U);

    for (code = (uint16_t)(low + 1U); code < high; code++)
    {
        chip.forced = code;

        if (max31865_read(&rtd) != MAX31865_ERR_NONE)
        {
            TEST_FAIL_MESSAGE("a code between the thresholds was not read");
        }

        if ((rtd.data.temperature != exact(code)) &&
            ((abs(rtd.data.temperature - exact(code)) > 1) || !near_half(code)))
        {
            char message[80];

            (void)snprintf(message, sizeof(message), "code %u: %ld, not %ld", (unsigned)code,
                           (long)rtd.data.temperature, (long)exact(code));
            TEST_FAIL_MESSAGE(message);
        }
    }

    TEST_ASSERT_EQUAL_UINT32((uint32_t)(high - low - 1U), conversions);
}

static void test_every_code_of_a_pt100(void)
{
    every_code(RREF_PT100, R0_PT100);
}

static void test_every_code_of_a_pt1000(void)
{
    /* A calibrated reference, and an RTD that is not quite 1000 Ohm at 0 C. */
    every_code(402137U, 100012U);
}

/*****************************************************************************************************/
/**
 * @brief The ends of the range read as -200 and 850 C.
 */
static void test_the_ends_of_the_range(void)
{
    init_pt100();

    chip.celsius = 850.0;
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));
    TEST_ASSERT_INT32_WITHIN(3, 85000, rtd.data.temperature);

    chip.celsius = -200.0;
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));
    TEST_ASSERT_INT32_WITHIN(3, -20000, rtd.data.temperature);
}

/*****************************************************************************************************/
/**
 * @brief A reference too small for 850 C keeps the high threshold at full scale.
 */
static void test_a_small_reference_clamps_the_threshold(void)
{
    init_with(MAX31865_WIRES_3, MAX31865_FILTER_50HZ, 15000U, R0_PT100);
    TEST_ASSERT_EQUAL_HEX8(0xFFU, chip.reg[3]);
    TEST_ASSERT_EQUAL_HEX8(0xFEU, chip.reg[4]);

    /* So only full scale itself, an open RTD, is a fault. */
    chip.forced = 32766;
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));
    chip.forced = 32767;
    TEST_ASSERT_EQUAL(MAX31865_ERR_FAULT, max31865_read(&rtd));
}

/*****************************************************************************************************/
/**
 * @brief An open RTD is a fault, and the temperature stays the one before. The next read clears it.
 */
static void test_an_open_rtd(void)
{
    init_pt100();
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));

    chip.forced = 32767;
    TEST_ASSERT_EQUAL(MAX31865_ERR_FAULT, max31865_read(&rtd));
    TEST_ASSERT_EQUAL(MAX31865_ERR_FAULT, rtd.data.result);
    TEST_ASSERT_EQUAL_HEX8(MAX31865_FAULT_HIGH, rtd.data.fault);
    TEST_ASSERT_INT32_WITHIN(3, 2437, rtd.data.temperature);

    /* Mended, and read again: the fault bits from before are gone. */
    chip.forced  = -1;
    chip.celsius = 30.0;
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));
    TEST_ASSERT_INT32_WITHIN(3, 3000, rtd.data.temperature);
}

/*****************************************************************************************************/
/**
 * @brief A short is a fault too.
 */
static void test_a_shorted_rtd(void)
{
    init_pt100();

    chip.forced = 0;
    TEST_ASSERT_EQUAL(MAX31865_ERR_FAULT, max31865_read(&rtd));
    TEST_ASSERT_EQUAL_HEX8(MAX31865_FAULT_LOW, rtd.data.fault);
    TEST_ASSERT_EQUAL_INT32(0, rtd.data.temperature);
}

/*****************************************************************************************************/
/**
 * @brief A pin out of the supply is a fault with its own bit.
 */
static void test_a_voltage_fault(void)
{
    init_pt100();

    chip.voltage = MAX31865_FAULT_VOLTAGE;
    TEST_ASSERT_EQUAL(MAX31865_ERR_FAULT, max31865_read(&rtd));
    TEST_ASSERT_EQUAL_HEX8(MAX31865_FAULT_VOLTAGE, rtd.data.fault);

    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));
}

/*****************************************************************************************************/
/**
 * @brief read_nb() returns at once, BUSY until the read is done, and the call after starts the next.
 */
static void test_read_nb_moves_the_read_on(void)
{
    uint32_t       steps = 0U;
    uint32_t       before;
    max31865_err_t err;

    init_pt100();

    TEST_ASSERT_EQUAL(MAX31865_ERR_BUSY, max31865_read_nb(&rtd));
    TEST_ASSERT_TRUE(chip.bias_on != NEVER);

    do
    {
        now += MS;
        steps++;
        err = max31865_read_nb(&rtd);
    }
    while (err == MAX31865_ERR_BUSY);

    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, err);
    TEST_ASSERT_TRUE(steps >= 77U);
    TEST_ASSERT_TRUE(steps <= 80U);
    TEST_ASSERT_EQUAL_UINT32(0U, pauses);
    TEST_ASSERT_INT32_WITHIN(3, 2437, rtd.data.temperature);

    /* The call after starts the next read, and the bias goes on again. */
    before = transfers;
    TEST_ASSERT_EQUAL(MAX31865_ERR_BUSY, max31865_read_nb(&rtd));
    TEST_ASSERT_TRUE(transfers > before);

    while (max31865_read_nb(&rtd) == MAX31865_ERR_BUSY)
    {
        now += MS;
    }

    TEST_ASSERT_EQUAL_UINT32(2U, conversions);
}

/*****************************************************************************************************/
/**
 * @brief max31865_read() during a read started by max31865_read_nb() ends that read.
 */
static void test_read_ends_a_read_nb_under_way(void)
{
    init_pt100();

    TEST_ASSERT_EQUAL(MAX31865_ERR_BUSY, max31865_read_nb(&rtd));
    now += 20U * MS;
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));
    TEST_ASSERT_EQUAL_UINT32(1U, conversions);
    TEST_ASSERT_INT32_WITHIN(3, 2437, rtd.data.temperature);
}

/*****************************************************************************************************/
/**
 * @brief A loop that comes back seldom only makes the read end later.
 */
static void test_a_slow_loop(void)
{
    max31865_err_t err;

    init_pt100();

    while ((err = max31865_read_nb(&rtd)) == MAX31865_ERR_BUSY)
    {
        now += 40U * MS;
    }

    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, err);
    TEST_ASSERT_INT32_WITHIN(3, 2437, rtd.data.temperature);
}

/*****************************************************************************************************/
/**
 * @brief A conversion started late in a tick is still read only once it has ended.
 */
static void late_in_a_tick(max31865_filter_t filter)
{
    uint64_t tick;

    init_with(MAX31865_WIRES_3, filter, RREF_PT100, R0_PT100);
    TEST_ASSERT_EQUAL(MAX31865_ERR_BUSY, max31865_read_nb(&rtd));

    /* The bias step ends 990 us into a tick, so the conversion starts there. */
    tick = now / MS;
    now  = ((tick + 11U) * MS) + 990U;
    TEST_ASSERT_EQUAL(MAX31865_ERR_BUSY, max31865_read_nb(&rtd));
    TEST_ASSERT_EQUAL_UINT32(1U, conversions);

    /* From then on, the loop comes back at the start of every tick. */
    do
    {
        now = ((now / MS) + 1U) * MS;
    }
    while (max31865_read_nb(&rtd) == MAX31865_ERR_BUSY);

    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, rtd.data.result);
    TEST_ASSERT_INT32_WITHIN(3, 2437, rtd.data.temperature);
}

static void test_late_in_a_tick(void)
{
    late_in_a_tick(MAX31865_FILTER_50HZ);
    tearDown();
    setUp();
    late_in_a_tick(MAX31865_FILTER_60HZ);
}

/*****************************************************************************************************/
/**
 * @brief A bit lost in any byte read back at init is NO_DEVICE.
 */
static void test_a_lost_bit_at_init(void)
{
    uint32_t byte;

    for (byte = 1U; byte <= 4U; byte++)
    {
        chip.corrupt  = byte;
        rtd.priv.hspi = &hspi;
        TEST_ASSERT_EQUAL(MAX31865_ERR_NO_DEVICE,
                          max31865_init(&rtd, &hspi, &port, GPIO_PIN_4, MAX31865_WIRES_3,
                                        MAX31865_FILTER_50HZ, RREF_PT100, R0_PT100));
        TEST_ASSERT_NULL(rtd.priv.hspi);
    }
}

/*****************************************************************************************************/
/**
 * @brief A transfer that fails at any point of a read ends it with SPI, and the bias off.
 */
static void test_a_transfer_fails_in_a_read(void)
{
    /* A read's transfers: bias on, 1-shot, the result, and bias off. An open RTD
       has one more, its fault bits, before the bias goes off. */
    static const struct
    {
        bool           open;
        uint32_t       fail;
        max31865_err_t result;

    } cases[] = {
        { false, 1U, MAX31865_ERR_SPI }, { false, 2U, MAX31865_ERR_SPI },
        { false, 3U, MAX31865_ERR_SPI }, { false, 4U, MAX31865_ERR_SPI },
        { true, 4U, MAX31865_ERR_SPI },  { true, 5U, MAX31865_ERR_FAULT },
    };
    size_t i;

    for (i = 0U; i < (sizeof(cases) / sizeof(cases[0])); i++)
    {
        setUp();
        init_pt100();
        TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));

        chip.celsius  = 30.0;
        chip.forced   = cases[i].open ? 32767 : -1;
        fail_transfer = transfers + cases[i].fail;

        /* The first fault says what went wrong. The temperature stays the one before. */
        TEST_ASSERT_EQUAL(cases[i].result, max31865_read(&rtd));
        TEST_ASSERT_EQUAL(cases[i].result, rtd.data.result);
        TEST_ASSERT_INT32_WITHIN(3, 2437, rtd.data.temperature);
        TEST_ASSERT_EQUAL_UINT8(0U, rtd.priv.step);

        /* The bias is off, but where turning it off was the transfer that failed. */
        bias_may_stay = (cases[i].fail == (cases[i].open ? 5U : 4U));
        tearDown();
    }
}

/*****************************************************************************************************/
/**
 * @brief Without an RTOS osal_pause() is nothing, and the wait still ends on time.
 */
static void test_the_wait_pauses(void)
{
    init_pt100();

    rtos = false;
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));
    TEST_ASSERT_TRUE(pauses > 1000U);

    pauses = 0U;
    rtos   = true;
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));
    TEST_ASSERT_TRUE(pauses >= 76U);
    TEST_ASSERT_TRUE(pauses <= 79U);
}

/*****************************************************************************************************/
/**
 * @brief init again in the middle of a read starts afresh, with the bias off.
 */
static void test_init_again_mid_read(void)
{
    init_pt100();
    TEST_ASSERT_EQUAL(MAX31865_ERR_BUSY, max31865_read_nb(&rtd));
    now += 20U * MS;
    TEST_ASSERT_EQUAL(MAX31865_ERR_BUSY, max31865_read_nb(&rtd));

    init_pt100();
    TEST_ASSERT_EQUAL_UINT8(0U, rtd.priv.step);
    TEST_ASSERT_EQUAL_HEX8(0U, chip.reg[0] & 0x80U);

    /* The conversion the first read started ends unread. */
    now += 100U * MS;
    TEST_ASSERT_EQUAL(MAX31865_ERR_NONE, max31865_read(&rtd));
    TEST_ASSERT_INT32_WITHIN(3, 2437, rtd.data.temperature);
}

/*****************************************************************************************************/
/**
 * @brief Every pointer argument is checked by assert_param, before anything is touched.
 */
static void test_null_pointers_are_caught_by_assert(void)
{
    volatile int call;

    init_pt100();
    transfers       = 0U;
    assert_expected = true;

    for (call = 0; call < NULL_CALLS; call++)
    {
        if (setjmp(assert_jump) == 0)
        {
            switch (call)
            {
                case 0:
                    (void)max31865_init(NULL, &hspi, &port, GPIO_PIN_4, MAX31865_WIRES_3,
                                        MAX31865_FILTER_50HZ, RREF_PT100, R0_PT100);
                    break;
                case 1:
                    (void)max31865_init(&rtd, NULL, &port, GPIO_PIN_4, MAX31865_WIRES_3,
                                        MAX31865_FILTER_50HZ, RREF_PT100, R0_PT100);
                    break;
                case 2:
                    (void)max31865_init(&rtd, &hspi, NULL, GPIO_PIN_4, MAX31865_WIRES_3,
                                        MAX31865_FILTER_50HZ, RREF_PT100, R0_PT100);
                    break;
                case 3: (void)max31865_read(NULL); break;
                default: (void)max31865_read_nb(NULL); break;
            }

            TEST_FAIL_MESSAGE("a NULL went through");
        }
    }

    TEST_ASSERT_EQUAL_UINT32(NULL_CALLS, asserts);
    TEST_ASSERT_EQUAL_PTR(&hspi, rtd.priv.hspi);
    TEST_ASSERT_EQUAL_UINT32(0U, transfers);
}

/*
 * ****************************************************************************************************
 * Main
 * ****************************************************************************************************
*/

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_sets_the_chip_up);
    RUN_TEST(test_init_wires_and_filter);
    RUN_TEST(test_init_refuses_what_cannot_work);
    RUN_TEST(test_init_finds_no_chip);
    RUN_TEST(test_init_reports_a_failed_transfer);
    RUN_TEST(test_reads_at_50hz);
    RUN_TEST(test_reads_at_60hz);
    RUN_TEST(test_every_code_of_a_pt100);
    RUN_TEST(test_every_code_of_a_pt1000);
    RUN_TEST(test_the_ends_of_the_range);
    RUN_TEST(test_a_small_reference_clamps_the_threshold);
    RUN_TEST(test_an_open_rtd);
    RUN_TEST(test_a_shorted_rtd);
    RUN_TEST(test_a_voltage_fault);
    RUN_TEST(test_read_nb_moves_the_read_on);
    RUN_TEST(test_read_ends_a_read_nb_under_way);
    RUN_TEST(test_a_slow_loop);
    RUN_TEST(test_late_in_a_tick);
    RUN_TEST(test_a_lost_bit_at_init);
    RUN_TEST(test_a_transfer_fails_in_a_read);
    RUN_TEST(test_the_wait_pauses);
    RUN_TEST(test_init_again_mid_read);
    RUN_TEST(test_null_pointers_are_caught_by_assert);
    return UNITY_END();
}
