/**
 * @file digital_signal_i.h
 * @brief DigitalSignal private definitions.
 *
 * This file is an implementation detail. It must not be included in
 * any public API-related headers.
 */
#include <stdint.h>
#include <stdbool.h>

#define DIGITAL_SIGNAL_PERIOD_SCALE (2U) /**< 10 ps period units to 5 ps, where a tick is exact */
#define DIGITAL_SIGNAL_T_TIM        3125 /**< 15.625 ns tick in 5 ps units */
#define DIGITAL_SIGNAL_T_TIM_DIV2   (DIGITAL_SIGNAL_T_TIM / 2) /**< half a tick, 5 ps units */

/**
 * @brief DigitalSignal structure type.
 */
struct DigitalSignal {
    bool start_level; /**< The level to begin the signal with. */
    uint32_t size; /**< Current period count contained in the instance. */
    uint32_t max_size; /**< Maximum period count this instance can hold. */
    int32_t remainder; /**< Left over after converting periods into ticks, 5 ps units. */
    uint32_t data[]; /**< Timer reload values: period in 15.625 ns ticks, minus 1. */
};
