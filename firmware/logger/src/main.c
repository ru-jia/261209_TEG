/*
 * TEG logger firmware (2026-12-10)
 *
 * What it does, in one loop:
 *   1. Read D0 (VOUT divider) and D1 (VSTORE divider) exactly like firmware/bringup
 *      (40 samples spread over 33.3 ms = two 60 Hz cycles, averaged).
 *   2. If a sensing event is due: check VOUT first, then wake the I2C bus, take one ADS1115
 *      reading of A0 (TEG voltage) and one SHT40 high-precision reading, and put the bus back to sleep.
 *   3. In closed-loop mode, update the controller that sets the event rate from the stored energy.
 *   4. Print one CSV line.
 * There is a line at least once per second, plus one extra line for every event, so the capacitor
 * voltage is always logged at 1 Hz or faster even when events are 30 s apart.
 *
 * Four modes, switched by typing a command (no reflash between runs):
 *   L  log only      ADC every second, I2C never touched. Same as bringup. Default after reset.
 *   F  fixed rate    one event every `interval` ms.
 *   P  closed loop   PI controller: picks the interval to hold stored energy near the setpoint.
 *   O  closed loop   harvest estimator + P: spends the estimated harvest, P pulls back to the setpoint.
 *
 * Guardrails against the nRF powering the sensors through SDA/SCL (see the overlay for 1 and 3):
 *   1. No internal pull-ups on D4/D5.
 *   2. Before every I2C transaction the firmware checks VOUT. If VOUT < vmin (default 3100 mV),
 *      the event is skipped and logged as skipped=1, err=-11.
 *   3. The I2C peripheral is suspended (pins disconnected) between events.
 * Also: before the first event, and again after any skipped or failed event, both sensors are reset
 * (ADS1115 general-call reset, SHT40 soft reset) and the ADS1115 is set to single-shot. This is the fix
 * for the stuck ~240 uW state seen on 2026-12-09.
 *
 * CSV columns:
 *   t_ms         time since boot
 *   mode         L / F / P
 *   d0_raw       mean ADC count, D0 (VOUT divider)          <- keep these for calibration
 *   d1_raw       mean ADC count, D1 (VSTORE divider)        <-
 *   d0_span      max - min of the 40 D0 samples (noise check)
 *   d1_span      max - min of the 40 D1 samples
 *   vout_mv      VOUT, nominal divider ratio x cal0 (cal0 = 1 until the ADC calibration sets it)
 *   vstore_mv    VSTORE, nominal divider ratio x cal1
 *   e_uj         stored energy 0.5*C*V^2 from this line's vstore_mv, microjoules
 *   e_filt_uj    the same, low-pass filtered (time constant `filt` s); this is what the controller uses
 *   interval_ms  event interval in force (0 in log-only mode)
 *   event        1 if this line includes a sensing event
 *   skipped      1 if an event was due but VOUT was below vmin
 *   ads_raw      ADS1115 A0 count (+-0.256 V range, 7.8125 uV per count)   } empty when there was
 *   teg_mv       the same in millivolts                                    } no event on this line
 *   sht_t_raw    SHT40 temperature word                                    }
 *   sht_rh_raw   SHT40 humidity word                                       }
 *   temp_c       SHT40 temperature                                         }
 *   rh           SHT40 relative humidity, %                                }
 *   err          0 ok; -EAGAIN skipped (VOUT low); -EILSEQ SHT40 checksum; other negative = I2C error
 *                (the boot banner prints the numbers)
 *   e_obs_uj     harvest estimator: its estimate of the stored energy, microjoules
 *   p_obs_uw     harvest estimator: net power into the capacitor with no sensing (harvest minus idle), uW
 *
 * Lines starting with '#' are comments (boot banner, echoed commands, parameter dumps).
 * Type `help` for the command list.
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/pm/device.h>
#include <zephyr/sys/printk.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- ADC part: unchanged from firmware/bringup ---------------- */

/* Nominal divider: 2.2 MOhm over 510 kOhm, in kOhm. */
#define R_TOP_KOHM 2200
#define R_BOT_KOHM 510

/* 40 samples, one every 833 us = 33.3 ms = two 60 Hz cycles */
#define N_AVG 40
#define SPACING_US 833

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

/* Average N_AVG samples of one channel, evenly spaced over two mains cycles. */
static int read_avg(const struct adc_dt_spec *ch, bool calibrate, int32_t *mean, int32_t *span)
{
	int32_t sum = 0, lo = INT32_MAX, hi = INT32_MIN;
	uint32_t t0 = k_cycle_get_32();

	for (int i = 0; i < N_AVG; i++) {
		int16_t raw = 0;

		/* Busy-wait until it is time for sample i, so the 40 samples are evenly spaced. */
		while (k_cyc_to_us_floor32(k_cycle_get_32() - t0) < (uint32_t)(i * SPACING_US)) {
		}
		int err = read_channel(ch, calibrate && i == 0, &raw);

		if (err < 0) {
			return err;
		}
		sum += raw;
		lo = MIN(lo, raw);
		hi = MAX(hi, raw);
	}
	*mean = sum / N_AVG;
	*span = hi - lo;
	return 0;
}

static int32_t pin_uv(const struct adc_dt_spec *ch, int32_t raw)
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

/* ---------------- Sensors on I2C ----------------
 * The bus is normally asleep (pins disconnected). Every function that talks to a sensor wakes it with
 * bus_wake() and puts it back with bus_sleep() when done.
 */

static const struct device *const i2c = DEVICE_DT_GET(DT_NODELABEL(i2c1));

#define ADS_ADDR 0x48
#define ADS_REG_CONV 0x00
#define ADS_REG_CONFIG 0x01
/*
 * ADS1115 config word, bit by bit (datasheet table 8-3):
 *   OS   [15]    1 = start one conversion (0 = do nothing)
 *   MUX  [14:12] 100 = AIN0 against GND (A0 = TEG+)
 *   PGA  [11:9]  101 = +-0.256 V full scale (the TEG gives tens of mV)
 *   MODE [8]     1 = single-shot: convert once, then power down by itself
 *   DR   [7:5]   100 = 128 samples/s, one conversion takes ~7.8 ms
 *   COMP [4:0]   00011 = comparator off
 */
#define ADS_CFG_IDLE 0x4B83  /* same settings, OS = 0: configure without starting */
#define ADS_CFG_START 0xCB83 /* OS = 1: start one conversion */
#define ADS_UV_PER_COUNT 7.8125f /* 256 mV / 32768 */

#define SHT_ADDR 0x44
#define SHT_CMD_SOFT_RESET 0x94
#define SHT_CMD_MEAS_HIGH 0xFD /* high precision, max 8.3 ms */

/* Both sensors convert at the same time; 10 ms covers the slower of the two. */
#define CONVERSION_WAIT_MS 10

struct sensor_result {
	int16_t ads_raw;
	uint16_t t_raw;
	uint16_t rh_raw;
};

static bool need_reset = true; /* reset both sensors before the next event */
static int64_t last_reset_ms;   /* uptime of the last successful reset */
/* Reset both sensors again at the first event after this many seconds (0 = only after failures).
 * On 2026-12-09 and 2026-12-10 a sensor drifted into a high-current state (about 240 uW, then about
 * 40 uW) without any I2C error, so a reset that only runs after failures never cleared it. */
static int32_t reset_period_s = 300;

/* SHT40 checksum: CRC-8, polynomial 0x31, start value 0xFF */
static uint8_t sht_crc(const uint8_t *d, int n)
{
	uint8_t crc = 0xFF;

	for (int i = 0; i < n; i++) {
		crc ^= d[i];
		for (int b = 0; b < 8; b++) {
			crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
		}
	}
	return crc;
}

static int ads_write_config(uint16_t cfg)
{
	uint8_t buf[3] = {ADS_REG_CONFIG, cfg >> 8, cfg & 0xFF};

	return i2c_write(i2c, buf, sizeof(buf), ADS_ADDR);
}

/* Bus must already be awake. */
static int sensors_reset(void)
{
	uint8_t gc_reset = 0x06;
	uint8_t sht_reset = SHT_CMD_SOFT_RESET;
	int err;

	/* ADS1115 general-call reset: byte 0x06 sent to address 0x00.
	 * Not fatal if nobody acknowledges it (seen on 2026-12-10: -5). The explicit single-shot config
	 * written at the end of this function puts the ADS1115 in the state we need either way. */
	err = i2c_write(i2c, &gc_reset, 1, 0x00);
	if (err < 0) {
		printk("# general-call reset not acknowledged (%d), continuing\n", err);
	}
	/* The SHT40 also obeys the general call and is unreachable for up to 1 ms while it restarts.
	 * Talking to it straight away was the -5 seen on 2026-12-10 12:36. */
	k_msleep(2);
	err = i2c_write(i2c, &sht_reset, 1, SHT_ADDR);
	if (err < 0) {
		printk("# reset failed: SHT40 soft reset (%d)\n", err);
		return err;
	}
	k_msleep(2); /* SHT40 needs up to 1 ms after a soft reset */
	err = ads_write_config(ADS_CFG_IDLE);
	if (err < 0) {
		printk("# reset failed: ADS1115 single-shot config (%d)\n", err);
	}
	return err;
}

static int bus_wake(void)
{
	int err = pm_device_action_run(i2c, PM_DEVICE_ACTION_RESUME);

	return (err == -EALREADY) ? 0 : err;
}

static void bus_sleep(void)
{
	(void)pm_device_action_run(i2c, PM_DEVICE_ACTION_SUSPEND);
}

/* One sensing event. Caller has already checked VOUT. */
static int sensor_event(struct sensor_result *r)
{
	uint8_t reg = ADS_REG_CONV;
	uint8_t cmd = SHT_CMD_MEAS_HIGH;
	uint8_t b[2];
	uint8_t s[6];
	int err = bus_wake();

	if (err == 0 && need_reset) {
		err = sensors_reset();
		if (err == 0) {
			need_reset = false;
			last_reset_ms = k_uptime_get();
			printk("# sensors reset (ADS1115 general call, SHT40 0x94, ADS single-shot)\n");
		}
	}
	/* `step` names the stage, so a failure line says exactly where it stopped. */
	const char *step = "bus wake / reset";

	if (err == 0) {
		step = "ADS1115 start";
		err = ads_write_config(ADS_CFG_START); /* ADS starts converting */
	}
	if (err == 0) {
		step = "SHT40 start";
		err = i2c_write(i2c, &cmd, 1, SHT_ADDR); /* SHT starts measuring */
	}
	if (err == 0) {
		k_msleep(CONVERSION_WAIT_MS);
		step = "ADS1115 read";
		err = i2c_write_read(i2c, ADS_ADDR, &reg, 1, b, 2);
	}
	if (err == 0) {
		r->ads_raw = (int16_t)((b[0] << 8) | b[1]);
		step = "SHT40 read";
		err = i2c_read(i2c, s, sizeof(s), SHT_ADDR);
	}
	if (err == 0) {
		step = "SHT40 checksum";
		if (sht_crc(s, 2) != s[2] || sht_crc(s + 3, 2) != s[5]) {
			err = -EILSEQ;
		} else {
			r->t_raw = (uint16_t)((s[0] << 8) | s[1]);
			r->rh_raw = (uint16_t)((s[3] << 8) | s[4]);
		}
	}
	bus_sleep();
	if (err != 0) {
		printk("# event failed at %s (%d)\n", step, err);
		need_reset = true; /* something went wrong: reset both sensors next time */
	}
	return err;
}

/*
 * Bring-up check (`probe` command): talk to each sensor once and print what it answers.
 *   ADS1115 at 0x48: read back the config register (0x4B83 or 0x8583 expected after a reset).
 *   SHT40 at 0x44:   read its serial number (command 0x89), checksum-verified.
 * A real read is a better test than an address scan, and it avoids zero-length I2C writes.
 * Caller checks VOUT.
 */
static void sensors_probe(void)
{
	uint8_t reg = ADS_REG_CONFIG;
	uint8_t cmd = 0x89;
	uint8_t b[2];
	uint8_t s[6];
	int err = bus_wake();

	if (err != 0) {
		printk("# probe: bus did not wake (%d)\n", err);
		return;
	}
	err = i2c_write_read(i2c, ADS_ADDR, &reg, 1, b, 2);
	if (err == 0) {
		printk("# probe: ADS1115 0x48 ok, config 0x%02x%02x\n", b[0], b[1]);
	} else {
		printk("# probe: ADS1115 0x48 no answer (%d)\n", err);
	}
	err = i2c_write(i2c, &cmd, 1, SHT_ADDR);
	if (err == 0) {
		k_msleep(2);
		err = i2c_read(i2c, s, sizeof(s), SHT_ADDR);
	}
	if (err == 0 && sht_crc(s, 2) == s[2] && sht_crc(s + 3, 2) == s[5]) {
		printk("# probe: SHT40 0x44 ok, serial %02x%02x%02x%02x\n", s[0], s[1], s[3], s[4]);
	} else {
		printk("# probe: SHT40 0x44 no answer or bad checksum (%d)\n", err);
	}
	bus_sleep();
}

/* ---------------- Settings that can be changed over serial ---------------- */

enum mode { MODE_LOG, MODE_FIXED, MODE_PID, MODE_OBS };
static const char mode_ch[] = {'L', 'F', 'P', 'O'};

static enum mode mode = MODE_LOG;
static int32_t interval_ms = 10000;  /* fixed-mode interval */
static float kp = 0.0f;              /* Hz per J of surplus energy */
static float ki = 0.0f;              /* Hz per (J*s) */
static float bias_hz = 0.1f;         /* event rate at zero error (the balance rate f*) */
static float setpoint_v = 4.0f;      /* target capacitor voltage; energy target = 0.5*C*V^2 */
static float cap_f = 0.17f;          /* capacitance of capacitor A, measured 2026-12-10 (nominal 0.1 F) */
static int32_t vmin_mv = 3100;       /* no I2C below this VOUT */
static float filt_s = 10.0f;         /* energy filter time constant */
static int32_t imin_ms = 200;        /* fastest allowed interval */
static int32_t imax_ms = 60000;      /* slowest allowed interval */
static float cal0 = 0.971f;          /* gain correction for vout_mv: D0 read 3 % high vs the meter (2026-12-09/10) */
static float cal1 = 1.022f;          /* gain correction for vstore_mv: D1 read 2.2 % low vs the meter */

static float eev_j = 36e-6f;          /* energy one sensing event costs the capacitor (Step 1: 33-39 uJ) */
static float tobs_s = 120.0f;        /* harvest estimator time constant */

/* Controller state */
static float integ = 0.0f;           /* integral of the energy error, J*s */
static int32_t pid_interval_ms = 10000;

static void print_params(void)
{
	printk("# params mode=%c interval=%d kp=%g ki=%g bias=%g setpoint=%.3f cap=%.4f vmin=%d "
	       "filt=%g imin=%d imax=%d cal0=%.4f cal1=%.4f rstper=%d eev=%.1f tobs=%g\n",
	       mode_ch[mode], interval_ms, (double)kp, (double)ki, (double)bias_hz,
	       (double)setpoint_v, (double)cap_f, vmin_mv, (double)filt_s, imin_ms, imax_ms,
	       (double)cal0, (double)cal1, reset_period_s, (double)(eev_j * 1e6f), (double)tobs_s);
}

static void print_help(void)
{
	printk("# commands (type, then Enter):\n"
	       "#   mode log|fixed|pid|obs  switch mode (log = no I2C; obs = harvest estimator + P)\n"
	       "#   interval <ms>         fixed-mode event interval\n"
	       "#   kp <Hz/J>  ki <Hz/(J*s)>  bias <Hz>   controller gains and balance rate\n"
	       "#   setpoint <V>          target capacitor voltage for closed loop\n"
	       "#   cap <F>               capacitance used for energy\n"
	       "#   vmin <mV>             no I2C below this VOUT\n"
	       "#   filt <s>              energy filter time constant\n"
	       "#   imin <ms>  imax <ms>  interval limits for closed loop\n"
	       "#   cal0 <x>  cal1 <x>    gain corrections for vout_mv and vstore_mv\n"
	       "#   rstper <s>            reset both sensors at the first event after this long (0 = off)\n"
	       "#   eev <uJ>  tobs <s>    event energy and time constant of the harvest estimator\n"
	       "#   once                  one event at the next line (any mode)\n"
	       "#   probe                 read both sensors once: ADS config, SHT serial (VOUT-gated)\n"
	       "#   reset                 reset both sensors before the next event\n"
	       "#   status                print all settings\n");
}

/* ---------------- Serial command input ----------------
 * Characters arrive over USB one at a time. uart_cb (below) collects them into rx_line and, at Enter,
 * puts the finished line into a small queue (cmd_q). The main loop takes lines out of the queue
 * while it waits, so typing never interrupts a measurement half-way through.
 */

#define CMD_LEN 64
K_MSGQ_DEFINE(cmd_q, CMD_LEN, 4, 1);
static char rx_line[CMD_LEN];
static int rx_pos;

/* Runs in interrupt context: collect characters, hand over each finished line. */
static void uart_cb(const struct device *dev, void *user_data)
{
	ARG_UNUSED(user_data);
	if (!uart_irq_update(dev)) {
		return;
	}
	while (uart_irq_rx_ready(dev)) {
		uint8_t c;

		if (uart_fifo_read(dev, &c, 1) != 1) {
			break;
		}
		if (c == '\r' || c == '\n') {
			if (rx_pos > 0) {
				rx_line[rx_pos] = '\0';
				(void)k_msgq_put(&cmd_q, rx_line, K_NO_WAIT);
				rx_pos = 0;
			}
		} else if (rx_pos < CMD_LEN - 1) {
			rx_line[rx_pos++] = (char)c;
		}
	}
}

static bool force_event;
static bool probe_requested;
static int64_t next_event_ms;

static void handle_command(char *line)
{
	char *arg = strchr(line, ' ');
	float v = 0.0f;
	bool has_arg = false;

	if (arg != NULL) {
		*arg++ = '\0';
		while (*arg == ' ') {
			arg++;
		}
		if (*arg != '\0') {
			char *end;

			v = strtof(arg, &end);
			has_arg = (end != arg);
		}
	}
	printk("# > %s%s%s\n", line, arg ? " " : "", arg ? arg : "");

	if (strcmp(line, "mode") == 0 && arg != NULL) {
		if (strcmp(arg, "log") == 0) {
			mode = MODE_LOG;
		} else if (strcmp(arg, "fixed") == 0) {
			mode = MODE_FIXED;
			next_event_ms = k_uptime_get();
		} else if (strcmp(arg, "pid") == 0) {
			mode = MODE_PID;
			integ = 0.0f; /* start the integral from zero */
			next_event_ms = k_uptime_get();
		} else if (strcmp(arg, "obs") == 0) {
			mode = MODE_OBS; /* the estimator has been running all along, so no reset needed */
			next_event_ms = k_uptime_get();
		} else {
			printk("# ? mode must be log, fixed, pid or obs\n");
			return;
		}
	} else if (strcmp(line, "interval") == 0 && has_arg && v >= 100) {
		interval_ms = (int32_t)v;
	} else if (strcmp(line, "kp") == 0 && has_arg) {
		kp = v;
	} else if (strcmp(line, "ki") == 0 && has_arg) {
		ki = v;
		integ = 0.0f; /* a new Ki starts from a clean integral (see pid_update) */
	} else if (strcmp(line, "bias") == 0 && has_arg && v > 0) {
		bias_hz = v;
	} else if (strcmp(line, "setpoint") == 0 && has_arg && v > 0) {
		setpoint_v = v;
	} else if (strcmp(line, "cap") == 0 && has_arg && v > 0) {
		cap_f = v;
	} else if (strcmp(line, "vmin") == 0 && has_arg) {
		vmin_mv = (int32_t)v;
	} else if (strcmp(line, "filt") == 0 && has_arg && v >= 0) {
		filt_s = v;
	} else if (strcmp(line, "imin") == 0 && has_arg && v >= 100) {
		imin_ms = (int32_t)v;
	} else if (strcmp(line, "imax") == 0 && has_arg && v >= 100) {
		imax_ms = (int32_t)v;
	} else if (strcmp(line, "eev") == 0 && has_arg && v > 0) {
		eev_j = v * 1e-6f;
	} else if (strcmp(line, "tobs") == 0 && has_arg && v >= 10) {
		tobs_s = v;
	} else if (strcmp(line, "rstper") == 0 && has_arg && v >= 0) {
		reset_period_s = (int32_t)v;
	} else if (strcmp(line, "cal0") == 0 && has_arg && v > 0) {
		cal0 = v;
	} else if (strcmp(line, "cal1") == 0 && has_arg && v > 0) {
		cal1 = v;
	} else if (strcmp(line, "once") == 0) {
		force_event = true;
		return;
	} else if (strcmp(line, "probe") == 0) {
		probe_requested = true;
		return;
	} else if (strcmp(line, "reset") == 0) {
		need_reset = true;
		return;
	} else if (strcmp(line, "status") == 0) {
		/* falls through to print_params */
	} else if (strcmp(line, "help") == 0) {
		print_help();
		return;
	} else {
		printk("# ? not understood (type help)\n");
		return;
	}
	print_params();
}

/* ---------------- Controller ---------------- */

/*
 * Event rate f = bias + kp*e + ki*integral(e),  e = E_filtered - E_target  (J).
 * More stored energy than the target -> sample faster; less -> sample slower.
 * The rate is clamped to [1/imax, 1/imin]. Anti-windup: the integral only grows while the output is
 * inside the limits, or while the error is pulling it back inside.
 */
static int32_t pid_update(float e_filt_j, float dt_s)
{
	float e_target = 0.5f * cap_f * setpoint_v * setpoint_v;
	float err = e_filt_j - e_target;
	float f_min = 1000.0f / (float)imax_ms;
	float f_max = 1000.0f / (float)imin_ms;
	float u = bias_hz + kp * err + ki * integ;
	bool saturated_high = (u > f_max) && (err > 0);
	bool saturated_low = (u < f_min) && (err < 0);

	/* Only integrate while the integral term is in use. Without this check, the integral kept
	 * growing during the P-only run (2026-12-10, +1.1 J*s by 15:48) and switched in all at once
	 * when Ki was set. */
	if (ki != 0.0f && !saturated_high && !saturated_low) {
		integ += err * dt_s;
	}
	u = bias_hz + kp * err + ki * integ;
	u = CLAMP(u, f_min, f_max);
	return (int32_t)(1000.0f / u);
}

/*
 * Harvest estimator (an "observer"; a fixed-gain Kalman filter for this plant).
 * It keeps two numbers:
 *   obs_e  the stored energy, J (a cleaner copy of the noisy measurement)
 *   obs_p  the net power into the capacitor with no sensing, W (harvest minus idle draw, "P0")
 * Every CSV line it does three things:
 *   1. predict: E should now be  obs_e + obs_p*dt - eev*(events on this line)
 *   2. compare the prediction with the measured E: the difference r is the "surprise"
 *   3. correct both numbers a little in the direction of the surprise:
 *        obs_e += a*r   with a = 2*dt/tobs       (the energy estimate follows the data)
 *        obs_p += b*r   with b = dt/tobs^2       (a lasting surprise must mean the harvest changed)
 * These two gains make both estimates settle like a critically damped system with time constant
 * tobs, so obs_p tracks changes in the harvest over about 2*tobs while ignoring the ADC noise.
 * It runs in every mode, so every log also records the harvest estimate (p_obs_uw column).
 */
static float obs_e;
static float obs_p;
static bool have_obs;

static void observer_update(float e_meas_j, float dt_s, int events)
{
	if (!have_obs || dt_s <= 0.0f) {
		obs_e = e_meas_j;
		obs_p = 0.0f;
		have_obs = true;
		return;
	}
	float a = MIN(2.0f * dt_s / tobs_s, 1.0f);
	float b = dt_s / (tobs_s * tobs_s);
	float e_pred = obs_e + obs_p * dt_s - eev_j * (float)events;
	float r = e_meas_j - e_pred;

	obs_e = e_pred + a * r;
	obs_p += b * r;
}

/*
 * Controller in obs mode: event rate f = obs_p / eev + kp * (obs_e - E_target).
 * The first term spends exactly the estimated harvest (feedforward); the second pulls the stored
 * energy back to the setpoint with time constant 1/(eev*kp). No integral term is needed: when the
 * harvest changes, obs_p follows it, which does the integral's job. And because obs_p is an estimate
 * of the plant rather than a controller state, it cannot wind up while the rate is at a limit.
 */
static int32_t obs_control(void)
{
	float e_target = 0.5f * cap_f * setpoint_v * setpoint_v;
	float f_min = 1000.0f / (float)imax_ms;
	float f_max = 1000.0f / (float)imin_ms;
	float u = obs_p / eev_j + kp * (obs_e - e_target);

	u = CLAMP(u, f_min, f_max);
	return (int32_t)(1000.0f / u);
}

/* ---------------- Main loop ---------------- */

#define ROW_PERIOD_MS 1000 /* at least one CSV line per second */

int main(void)
{
	const struct device *console = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
	bool calibrate = true;
	bool have_filt = false;
	float e_filt_j = 0.0f;
	int64_t last_row_ms;
	int64_t next_row_ms;
	char line[CMD_LEN];

	if (!adc_is_ready_dt(&ch_vout) || !adc_is_ready_dt(&ch_vst)) {
		printk("# error: ADC not ready\n");
		return 0;
	}
	if (adc_channel_setup_dt(&ch_vout) < 0 || adc_channel_setup_dt(&ch_vst) < 0) {
		printk("# error: ADC channel setup failed\n");
		return 0;
	}
	if (gpio_is_ready_dt(&led)) {
		gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
	}
	/* I2C off straight away; it is only woken for events, scans and resets. */
	if (device_is_ready(i2c)) {
		bus_sleep();
	} else {
		printk("# error: I2C not ready\n");
	}
	if (device_is_ready(console)) {
		uart_irq_callback_user_data_set(console, uart_cb, NULL);
		uart_irq_rx_enable(console);
	}

	k_sleep(K_SECONDS(2)); /* give the USB serial port time to enumerate */
	printk("# TEG logger, divider %d/%d kOhm, gain 1/2, 14-bit, %d-sample average over 33.3 ms\n",
	       R_TOP_KOHM, R_BOT_KOHM, N_AVG);
	printk("# I2C: no internal pull-ups, suspended between events, VOUT-gated; starts in log-only mode\n");
	printk("# err codes: %d = skipped (VOUT < vmin), %d = SHT40 checksum, other negative = I2C error\n",
	       -EAGAIN, -EILSEQ);
	print_params();
	printk("t_ms,mode,d0_raw,d1_raw,d0_span,d1_span,vout_mv,vstore_mv,e_uj,e_filt_uj,interval_ms,"
	       "event,skipped,ads_raw,teg_mv,sht_t_raw,sht_rh_raw,temp_c,rh,err,e_obs_uj,p_obs_uw\n");

	last_row_ms = k_uptime_get();
	next_row_ms = last_row_ms;
	next_event_ms = last_row_ms;

	/*
	 * The main loop. Each pass produces exactly one CSV line:
	 *   Step 1  wait until the next line or event is due, handling typed commands meanwhile
	 *   Step 2  read both dividers (VOUT and VSTORE)
	 *   Step 3  turn VSTORE into stored energy and filter it
	 *   Step 4  if an event is due: check VOUT, then read the sensors
	 *   Step 5  closed loop only: let the controller choose the next interval
	 *   Step 6  print the line
	 */
	while (1) {
		/* ---- Step 1: wait. Whichever comes first: the next 1 s line or the next event. ---- */
		int64_t wake_ms = next_row_ms;

		if (mode != MODE_LOG && next_event_ms < wake_ms) {
			wake_ms = next_event_ms;
		}
		/* k_msgq_get sleeps until a typed command arrives or wake_ms is reached, whichever is first.
		 * A command is handled at once, then we go back to waiting. */
		while (k_msgq_get(&cmd_q, line, K_TIMEOUT_ABS_MS(wake_ms)) == 0) {
			handle_command(line);
			if (force_event || probe_requested) {
				break;
			}
			if (mode != MODE_LOG && next_event_ms < wake_ms) {
				wake_ms = next_event_ms; /* a mode change can make an event due sooner */
			}
		}

		/* ---- Step 2: read the two dividers (same averaging as bringup). ---- */
		int64_t now = k_uptime_get();
		int32_t r0 = 0, r1 = 0, s0 = 0, s1 = 0;
		int e0 = read_avg(&ch_vout, calibrate, &r0, &s0);
		int e1 = read_avg(&ch_vst, false, &r1, &s1);

		calibrate = false;
		if (e0 < 0 || e1 < 0) {
			printk("# ADC error %d %d\n", e0, e1);
			next_row_ms = now + ROW_PERIOD_MS;
			continue;
		}

		/* ---- Step 3: voltages, stored energy E = 1/2 C V^2, and its filtered value. ---- */
		int32_t vout_mv = (int32_t)((float)node_mv(pin_uv(&ch_vout, r0)) * cal0);
		int32_t vst_mv = (int32_t)((float)node_mv(pin_uv(&ch_vst, r1)) * cal1);
		float v_st = (float)vst_mv / 1000.0f;
		float e_j = 0.5f * cap_f * v_st * v_st;
		float dt_s = (float)(now - last_row_ms) / 1000.0f;

		/* Low-pass filter on energy: the ADC noise (~+-4 mV) is much bigger than one event. */
		if (!have_filt || filt_s <= 0.0f) {
			e_filt_j = e_j;
			have_filt = true;
		} else {
			e_filt_j += (dt_s / (filt_s + dt_s)) * (e_j - e_filt_j);
		}

		/* ---- Step 4: sensing event, if one is due (or `once` was typed). ---- */
		bool due = force_event || (mode != MODE_LOG && now >= next_event_ms);
		int event = 0, skipped = 0, err = 0;
		struct sensor_result sr = {0};

		if (probe_requested) {
			probe_requested = false;
			if (vout_mv < vmin_mv) {
				printk("# probe skipped: VOUT %d mV < vmin %d mV\n", vout_mv, vmin_mv);
			} else {
				sensors_probe();
			}
		}

		/* Periodic sensor reset: clears a sensor stuck in a high-current state (see reset_period_s).
		 * It runs inside the next event, adds a few ms of I2C and one '#' line to the log. */
		if (due && reset_period_s > 0 && now - last_reset_ms >= (int64_t)reset_period_s * 1000) {
			need_reset = true;
		}

		if (due) {
			force_event = false;
			if (vout_mv < vmin_mv) {
				skipped = 1;
				err = -EAGAIN; /* -11 */
				need_reset = true; /* the sensors may have browned out */
			} else {
				if (gpio_is_ready_dt(&led)) {
					gpio_pin_set_dt(&led, 1);
				}
				err = sensor_event(&sr);
				event = (err == 0);
				if (gpio_is_ready_dt(&led)) {
					gpio_pin_set_dt(&led, 0);
				}
			}
		}

		/* ---- Step 5: which interval is in force, and when the next event is due.
		 * Fixed mode: the typed interval. Closed loop: whatever the controller says now. ---- */
		int32_t iv = 0;

		observer_update(e_j, dt_s, event); /* harvest estimate, every line, every mode */

		if (mode == MODE_FIXED) {
			iv = interval_ms;
		} else if (mode == MODE_PID) {
			pid_interval_ms = pid_update(e_filt_j, dt_s);
			iv = pid_interval_ms;
		} else if (mode == MODE_OBS) {
			pid_interval_ms = obs_control();
			iv = pid_interval_ms;
		}
		if (mode != MODE_LOG && due) {
			next_event_ms += iv;
			if (next_event_ms <= now) {
				next_event_ms = now + iv; /* fell behind: restart the cadence from now */
			}
		} else if ((mode == MODE_PID || mode == MODE_OBS) && next_event_ms > now + iv) {
			next_event_ms = now + iv; /* the controller sped up: don't wait out the old interval */
		}

		/* ---- Step 6: print one CSV line. Sensor columns are filled only for a successful event. ---- */
		char sens[80];

		if (event) {
			float t_c = -45.0f + 175.0f * (float)sr.t_raw / 65535.0f;
			float rh = -6.0f + 125.0f * (float)sr.rh_raw / 65535.0f;

			rh = CLAMP(rh, 0.0f, 100.0f);
			snprintk(sens, sizeof(sens), "%d,%.4f,%u,%u,%.2f,%.2f", sr.ads_raw,
				 (double)((float)sr.ads_raw * ADS_UV_PER_COUNT / 1000.0f), sr.t_raw,
				 sr.rh_raw, (double)t_c, (double)rh);
		} else {
			strcpy(sens, ",,,,,"); /* six empty fields */
		}

		printk("%lld,%c,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%s,%d,%d,%.2f\n", now, mode_ch[mode], r0,
		       r1, s0, s1, vout_mv, vst_mv, (int32_t)(e_j * 1e6f), (int32_t)(e_filt_j * 1e6f), iv,
		       event, skipped, sens, err, (int32_t)(obs_e * 1e6f), (double)(obs_p * 1e6f));

		last_row_ms = now;
		if (now >= next_row_ms) {
			next_row_ms += ROW_PERIOD_MS;
			if (next_row_ms <= now) {
				next_row_ms = now + ROW_PERIOD_MS;
			}
		}
	}
	return 0;
}
