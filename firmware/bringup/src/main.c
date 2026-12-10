/*
 * TEG bring-up firmware (2026-12-09)
 * Once per second: read D0 (VOUT divider) and D1 (VSTORE divider), print one CSV line over USB serial, blink the LED.
 * I2C is not compiled in, so SDA/SCL stay disconnected inputs and cannot power the sensors.
 *
 * CSV columns:
 *   t_ms       time since boot
 *   d0_raw     raw ADC count, D0 (VOUT divider)
 *   d1_raw     raw ADC count, D1 (VSTORE divider)
 *   d0_uv      voltage at the D0 pin, microvolts (nominal conversion)
 *   d1_uv      voltage at the D1 pin, microvolts
 *   vout_mv    VOUT estimated with the nominal divider ratio, millivolts
 *   vstore_mv  VSTORE estimated with the nominal divider ratio, millivolts
 * The nominal ratio is replaced later by the ADC calibration fit; the raw counts are what to keep.
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Nominal divider: 2.2 MOhm over 510 kOhm, in kOhm. */
#define R_TOP_KOHM 2200
#define R_BOT_KOHM 510

static const struct adc_dt_spec ch_vout = ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 0);
static const struct adc_dt_spec ch_vst = ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 1);
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

static int read_channel(const struct adc_dt_spec *ch, bool calibrate, int16_t *raw)
{
	struct adc_sequence seq = {
		.buffer = raw,
		.buffer_size = sizeof(*raw),
		.calibrate = calibrate,
	};
	int err = adc_sequence_init_dt(ch, &seq);

	if (err < 0) {
		return err;
	}
	return adc_read_dt(ch, &seq);
}

static int32_t pin_uv(const struct adc_dt_spec *ch, int16_t raw)
{
	int32_t uv = raw;

	if (adc_raw_to_microvolts_dt(ch, &uv) < 0) {
		return INT32_MIN;
	}
	return uv;
}

static int32_t node_mv(int32_t uv)
{
	/* undo the divider: V_node = V_pin * (R_top + R_bot) / R_bot */
	return (int32_t)(((int64_t)uv * (R_TOP_KOHM + R_BOT_KOHM)) / R_BOT_KOHM / 1000);
}

int main(void)
{
	bool calibrate = true;

	if (!adc_is_ready_dt(&ch_vout) || !adc_is_ready_dt(&ch_vst)) {
		printk("error: ADC not ready\n");
		return 0;
	}
	if (adc_channel_setup_dt(&ch_vout) < 0 || adc_channel_setup_dt(&ch_vst) < 0) {
		printk("error: ADC channel setup failed\n");
		return 0;
	}
	if (gpio_is_ready_dt(&led)) {
		gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
	}

	k_sleep(K_SECONDS(2)); /* give the USB serial port time to enumerate */
	printk("# TEG bring-up, divider %d/%d kOhm, gain 1/2, 14-bit, no I2C\n", R_TOP_KOHM, R_BOT_KOHM);
	printk("t_ms,d0_raw,d1_raw,d0_uv,d1_uv,vout_mv,vstore_mv\n");

	while (1) {
		int16_t r0 = 0, r1 = 0;
		int e0 = read_channel(&ch_vout, calibrate, &r0);
		int e1 = read_channel(&ch_vst, false, &r1);

		calibrate = false;
		if (e0 < 0 || e1 < 0) {
			printk("%lld,ERR,%d,%d\n", k_uptime_get(), e0, e1);
		} else {
			int32_t u0 = pin_uv(&ch_vout, r0);
			int32_t u1 = pin_uv(&ch_vst, r1);

			printk("%lld,%d,%d,%d,%d,%d,%d\n", k_uptime_get(), r0, r1, u0, u1,
			       node_mv(u0), node_mv(u1));
		}

		if (gpio_is_ready_dt(&led)) {
			gpio_pin_set_dt(&led, 1);
			k_sleep(K_MSEC(20));
			gpio_pin_set_dt(&led, 0);
		}
		k_sleep(K_MSEC(980));
	}
	return 0;
}
