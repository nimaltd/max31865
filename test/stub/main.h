/**
 * @file        main.h
 * @brief       Host stub standing in for the CubeMX generated main.h and the HAL.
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
 * @note        This file exists only so the library can be compiled and tested
 *              on a PC. It is not part of the shipped library, and it is never
 *              on the include path of a real STM32 build.
 */

#ifndef MAIN_H
#define MAIN_H

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <stdint.h>

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

#define __IO                        volatile

/* As the HAL defines it with USE_FULL_ASSERT set, so the tests see a NULL
   argument stopped. The tests define assert_failed(). */
#define assert_param(expr)          ((expr) ? (void)0U : assert_failed((uint8_t *)__FILE__, __LINE__))

/* The values the HAL has, from the STM32F0 one. */
#define HAL_MAX_DELAY               0xFFFFFFFFU

#define GPIO_PIN_4                  ((uint16_t)0x0010)

#define SPI_PHASE_1EDGE             0x00000000U
#define SPI_PHASE_2EDGE             0x00000001U
#define SPI_DATASIZE_4BIT           0x00000300U
#define SPI_DATASIZE_8BIT           0x00000700U

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief What HAL functions return.
 */
typedef enum
{
    HAL_OK      = 0, /**< Done.    */
    HAL_ERROR   = 1, /**< Refused. */
    HAL_BUSY    = 2, /**< Busy.    */
    HAL_TIMEOUT = 3, /**< Late.    */

} HAL_StatusTypeDef;

/*****************************************************************************************************/
/**
 * @brief The level of a pin.
 */
typedef enum
{
    GPIO_PIN_RESET = 0, /**< Low.  */
    GPIO_PIN_SET   = 1, /**< High. */

} GPIO_PinState;

/*****************************************************************************************************/
/**
 * @brief A port. The tests know it by its address, and its pins are in their model.
 */
typedef struct
{
    __IO uint32_t ODR; /**< C wants a member. */

} GPIO_TypeDef;

/*****************************************************************************************************/
/**
 * @brief How CubeMX set the SPI up. The library checks two of them.
 */
typedef struct
{
    uint32_t CLKPhase; /**< SPI_PHASE_1EDGE or SPI_PHASE_2EDGE.  */
    uint32_t DataSize; /**< SPI_DATASIZE_ values.                */

} SPI_InitTypeDef;

/*****************************************************************************************************/
/**
 * @brief An SPI, as CubeMX sets it up.
 */
typedef struct
{
    SPI_InitTypeDef Init; /**< Its settings. */

} SPI_HandleTypeDef;

/*
 * ****************************************************************************************************
 * Public function prototypes
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Where a failed assert_param lands. The tests define it.
 */
void assert_failed(uint8_t *file, uint32_t line);

/*****************************************************************************************************/
/**
 * @brief The ms since start up. In the model, every call takes a little time.
 */
uint32_t HAL_GetTick(void);

/*****************************************************************************************************/
/**
 * @brief Wait. osal calls it bare metal; max31865 and its tests do not.
 */
void HAL_Delay(uint32_t Delay);

/*****************************************************************************************************/
/**
 * @brief Drive pins high or low.
 */
void HAL_GPIO_WritePin(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin, GPIO_PinState PinState);

/*****************************************************************************************************/
/**
 * @brief Send and receive Size bytes at once. The tests have the chip at the other end.
 */
HAL_StatusTypeDef HAL_SPI_TransmitReceive(SPI_HandleTypeDef *hspi, uint8_t *pTxData,
                                          uint8_t *pRxData, uint16_t Size, uint32_t Timeout);

/*****************************************************************************************************/
/**
 * @brief The exception running, 0 in thread mode. CMSIS core gives the real one; osal asks it.
 */
uint32_t __get_IPSR(void);

/*****************************************************************************************************/
/**
 * @brief PRIMASK, 1 while every interrupt is masked. osal's critical section reads it.
 */
uint32_t __get_PRIMASK(void);

/*****************************************************************************************************/
/**
 * @brief Set PRIMASK, as osal's critical section does on its way out.
 */
void __set_PRIMASK(uint32_t priMask);

/*****************************************************************************************************/
/**
 * @brief Mask every interrupt, as osal's critical section does on its way in.
 */
void __disable_irq(void);

#endif /* MAIN_H */
