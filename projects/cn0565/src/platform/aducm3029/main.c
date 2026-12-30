/***************************************************************************//**
 *   @file   main.c
 *   @brief  Main file for ADuCM3029 platform of cn0565 project.
 *   @author Kister Genesis Jimenez (kister.jimenez@analog.com)
********************************************************************************
 * Copyright (c) 2023-2026 Analog Devices, Inc.
 *
 * SPDX-License-Identifier: BSD-3-Clause
*******************************************************************************/

#include <sys/platform.h>
#include "parameters.h"
#include "common_data.h"
#include "no_os_gpio.h"

extern int example_main();

/**
 * @brief Blink the ERR LED until reset, on a CPU fault or failed startup.
 *
 * Uses only registers, because drivers may not work after a fault.
 */
void HardFault_Handler(void)
{
	SysTick->LOAD = 13000000 - 1; /* 0.5 s at 26 MHz */
	SysTick->VAL = 0;
	SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;

	while (true) {
		*pREG_GPIO1_TGL = 1 << (ERR_LED_PIN % 16);
		while (!(SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk))
			;
	}
}

void MemManage_Handler(void) __attribute__((alias("HardFault_Handler")));
void BusFault_Handler(void) __attribute__((alias("HardFault_Handler")));
void UsageFault_Handler(void) __attribute__((alias("HardFault_Handler")));

/***************************************************************************//**
 * @brief Main function execution for ADuCM3029 platform.
 *
 * @return ret - Result of the enabled examples execution.
*******************************************************************************/
int main()
{
	int ret;
	struct no_os_gpio_desc *gp0;
	struct no_os_gpio_desc *err_led;
	struct no_os_gpio_init_param err_led_ip = {
		.number = ERR_LED_PIN,
		.platform_ops = GPIO_OPS,
	};

	ret = no_os_gpio_get(&err_led, &err_led_ip);
	if (ret)
		return ret;

	ret = no_os_gpio_direction_output(err_led, NO_OS_GPIO_LOW);
	if (ret)
		return ret;

	ret = platform_init();
	if (ret)
		goto error;

	/* aducm3029 hack: initialize gpio before irq, otherwise it doesn't work */
	ret = no_os_gpio_get(&gp0, &cn0565_ad5940_ip.gp0_gpio_init);
	if (ret)
		goto error;

	/* Returns only on failure */
	ret = example_main();

error:
	HardFault_Handler();

	return ret;
}
