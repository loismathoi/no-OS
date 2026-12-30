/***************************************************************************//**
 *   @file   eit_iio.c
 *   @brief  IIO EIT example for cn0565 project.
 *   @author Kister Genesis Jimenez (kister.jimenez@analog.com)
********************************************************************************
 * Copyright (c) 2023-2026 Analog Devices, Inc.
 *
 * SPDX-License-Identifier: BSD-3-Clause
*******************************************************************************/

#include "common_data.h"
#include "no_os_error.h"
#include "no_os_gpio.h"
#include "no_os_i2c.h"
#include "no_os_timer.h"
#include "no_os_util.h"
#include "ad5940.h"
#include "bia_measurement.h"
#include "iio_ad5940.h"
#include "iio_adg2128.h"
#include "iio_app.h"

struct no_os_i2c_desc *i2c;

static struct no_os_gpio_desc *run_led;
static struct no_os_timer_desc *run_timer;

/**
 * @brief Set up the RUN LED and the timer that paces it.
 * @return 0 in case of success, negative error code otherwise.
 */
static int run_led_init(void)
{
	int ret;
	struct no_os_gpio_init_param led_ip = {
		.number = RUN_LED_PIN,
		.platform_ops = GPIO_OPS,
	};
	/* Timer 0 is shared with the delay functions */
	struct no_os_timer_init_param timer_ip = {
		.id = 0,
		.freq_hz = RUN_LED_TOGGLE_HZ,
		.platform_ops = TIMER_OPS,
	};

	ret = no_os_gpio_get(&run_led, &led_ip);
	if (ret)
		return ret;

	ret = no_os_gpio_direction_output(run_led, NO_OS_GPIO_LOW);
	if (ret)
		return ret;

	ret = no_os_timer_init(&run_timer, &timer_ip);
	if (ret)
		return ret;

	return no_os_timer_start(run_timer);
}

/**
 * @brief Turn off the AFE LED once no measurement has started for a while.
 * @param dev - The AD5940 descriptor.
 * @param ticks - Current value of the RUN LED timer.
 * @return 0 in case of success, negative error code otherwise.
 */
static int afe_led_step(struct ad5940_dev *dev, uint32_t ticks)
{
	static uint32_t last_ticks;
	static bool on;
	AppBiaCfg_Type *cfg;
	int ret;

	AppBiaGetCfg(&cfg);
	/* Every measurement start sets the count to 0, even if it fails later */
	if (cfg->FifoDataCount != UINT32_MAX) {
		cfg->FifoDataCount = UINT32_MAX;
		last_ticks = ticks;
		on = true;
	}

	if (!on || ticks - last_ticks < LED_HOLD_TICKS)
		return 0;

	/* The AFE hibernates after a measurement */
	ret = ad5940_WakeUp(dev, 10);
	if (ret < 0)
		return ret;

	ret = ad5940_SEQGpioCtrlS(dev, AGPIO_Pin2);
	if (ret)
		return ret;

	on = false;

	return 0;
}

/**
 * @brief Update the RUN and AFE LEDs from the main loop.
 *
 * RUN is steady when idle and blinks while commands come in.
 * @param dev - The AD5940 descriptor.
 * @param busy - True if a command was handled in this step.
 * @return 0 in case of success, negative error code otherwise.
 */
static int led_step(struct ad5940_dev *dev, bool busy)
{
	static uint32_t last_busy;
	int ret;
	uint32_t ticks;

	ret = no_os_timer_counter_get(run_timer, &ticks);
	if (ret)
		return ret;

	if (busy)
		last_busy = ticks;

	ret = no_os_gpio_set_value(run_led, ticks - last_busy >= LED_HOLD_TICKS
				   || (ticks & 1));
	if (ret)
		return ret;

	return afe_led_step(dev, ticks);
}

/**
 * @brief Set up the AFE LED, active low on AFE GPIO2.
 *
 * The measurement sequence clears SYNCEXTDEVICE bit 2, which turns it on.
 * GPIO0 and GPIO1 keep the setup from ad5940_init().
 * @param dev - The AD5940 descriptor.
 * @return 0 in case of success, negative error code otherwise.
 */
static int afe_led_init(struct ad5940_dev *dev)
{
	int ret;

	ret = ad5940_SEQGpioCtrlS(dev, AGPIO_Pin2);
	if (ret)
		return ret;

	ret = ad5940_AGPIOFuncCfg(dev, GP0_INT | GP1_GPIO | GP2_SYNC);
	if (ret)
		return ret;

	return ad5940_AGPIOOen(dev, AGPIO_Pin0 | AGPIO_Pin1 | AGPIO_Pin2);
}

/***************************************************************************//**
 * @brief IIO example main execution.
 *
 * @return ret - Result of the example execution. If working correctly, will
 *               loop forever and will not return.
*******************************************************************************/
int example_main()
{
	int ret;
	struct iio_app_desc *app;
	struct iio_app_init_param app_init_param = { 0 };
	struct ad5940_iio_dev *ad5940_iio = NULL;
	struct ad5940_iio_init_param ad5940_iio_ip = {
		.ad5940_init = &cn0565_ad5940_ip,
	};
	struct adg2128_iio_dev *adg2128_iio = NULL;

	ret = no_os_i2c_init(&i2c, &cn0565_i2c_ip);
	if (ret)
		return ret;

	ret = ad5940_iio_init(&ad5940_iio, &ad5940_iio_ip);
	if (ret < 0)
		return ret;

	ret = afe_led_init(ad5940_iio->ad5940);
	if (ret)
		return ret;

	ret = adg2128_iio_init(&adg2128_iio, i2c);
	if (ret < 0)
		return ret;

	struct iio_app_device devices[] = {
		{
			.name = "ad5940",
			.dev = ad5940_iio,
			.dev_descriptor = ad5940_iio->iio,
			.read_buff = NULL,
			.write_buff = NULL
		},
		{
			.name = "adg2128",
			.dev = adg2128_iio,
			.dev_descriptor = adg2128_iio->iio_dev,
		},
	};

	app_init_param.devices = devices;
	app_init_param.nb_devices = NO_OS_ARRAY_SIZE(devices);
	app_init_param.uart_init_params = cn0565_uart_ip;

	ret = iio_app_init(&app, app_init_param);
	if (ret)
		return ret;

	ret = run_led_init();
	if (ret)
		return ret;

	/* iio_app_run() hides the status that tells if a command was handled */
	while (true) {
		ret = iio_step(app->iio_desc);
		if (ret && ret != -EAGAIN && ret != -ENOTCONN
		    && ret != -NO_OS_EOVERRUN)
			return ret;

		ret = led_step(ad5940_iio->ad5940, ret != -EAGAIN);
		if (ret)
			return ret;
	}
}
