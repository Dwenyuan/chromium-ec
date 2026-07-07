/* Copyright 2025 The ChromiumOS Authors
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "bbram.h"
#include "charge_manager.h"
#include "charge_state.h"
#include "chipset.h"
#include "common.h"
#include "console.h"
#include "dps.h"
#include "extpower.h"
#include "gpio.h"
#include "hooks.h"
#include "math_util.h"
#include "power.h"
#include "power_button.h"
#include "system.h"
#include "usb_pd.h"
#include "util.h"

#include <zephyr/logging/log.h>

#include <dt-bindings/battery.h>

LOG_MODULE_DECLARE(rauru, CONFIG_RAURU_LOG_LEVEL);

#define CPRINTS(format, args...) cprints(CC_SYSTEM, format, ##args)
#define CPRINTF(format, args...) cprintf(CC_SYSTEM, format, ##args)

bool navi_is_more_efficient(int curr_mv, int prev_mv, int batt_mv, int batt_mw,
			    int input_mw)
{
	int batt_state;

	battery_status(&batt_state);

	/* Choose 15V PDO or higher when battery is full. */
	if ((batt_state & SB_STATUS_FULLY_CHARGED) && (curr_mv >= 15000) &&
	    (prev_mv < 15000 || curr_mv <= prev_mv)) {
		return true;
	} else {
		return false;
	}
}

__override struct dps_config_t dps_config = {
	.k_less_pwr = 26,
	.k_more_pwr = 50,
	.k_sample = 1,
	.k_window = 3,
	.t_stable = 10 * USEC_PER_SEC,
	.t_check = 5 * USEC_PER_SEC,
	.is_more_efficient = &navi_is_more_efficient,
};

static const struct device *const bbram_dev =
	COND_CODE_1(DT_HAS_CHOSEN(cros_ec_bbram),
		    DEVICE_DT_GET(DT_CHOSEN(cros_ec_bbram)), NULL);

static int system_get_battkeep(uint32_t *value)
{
	if (bbram_dev == NULL) {
		LOG_ERR("bbram_dev doesn't binding");
		return -EC_ERROR_INVAL;
	}

	if (system_bbram_read(bbram_dev, BBRAM_REGION_OFFSET(board_batt_keep),
			      BBRAM_REGION_SIZE(board_batt_keep),
			      (uint8_t *)value)) {
		return -EC_ERROR_INVAL;
	}

	return 0;
}

static int system_set_battkeep(uint32_t value)
{
	if (bbram_dev == NULL) {
		LOG_ERR("bbram_dev doesn't binding");
		return -EC_ERROR_INVAL;
	}

	return system_bbram_write(bbram_dev,
				  BBRAM_REGION_OFFSET(board_batt_keep),
				  BBRAM_REGION_SIZE(board_batt_keep),
				  (uint8_t *)&value);
}

#ifdef CONFIG_BOARD_PREVENT_POWERON_CUSTOM
__override bool board_prevent_power_on_custom(void)
{
	uint32_t board_batt_keep_val;

	system_get_battkeep(&board_batt_keep_val);
	if ((board_batt_keep_val == 0) || (board_batt_keep_val == 0xA5A5A5A5)) {
		if ((battery_is_present() == BP_YES) &&
		    !extpower_is_present()) {
			return true;
		}
		board_batt_keep_val = 0xA2A2A2A2;
		system_set_battkeep(board_batt_keep_val);
		return false;
	} else {
		return false;
	}
}

static void ac_change_clear_reset_cause(void)
{
	uint32_t board_batt_keep_val;
	system_get_battkeep(&board_batt_keep_val);
	if (((board_batt_keep_val == 0) ||
	     (board_batt_keep_val == 0xA5A5A5A5)) &&
	    extpower_is_present()) {
		board_batt_keep_val = 0xA1A1A1A1;
		system_set_battkeep(board_batt_keep_val);
		system_reset(SYSTEM_RESET_HARD);
	}
}
DECLARE_HOOK(HOOK_AC_CHANGE, ac_change_clear_reset_cause, HOOK_PRIO_DEFAULT);
#endif /* CONFIG_BOARD_PREVENT_POWERON_CUSTOM */

static void check_first_boot(void)
{
	uint32_t board_batt_keep_val = 0;
	system_get_battkeep(&board_batt_keep_val);

	if (board_batt_keep_val == 0x00) {
		board_batt_keep_val = 0xA5A5A5A5;
		system_set_battkeep(board_batt_keep_val);
	}
}
DECLARE_HOOK(HOOK_INIT, check_first_boot, HOOK_PRIO_DEFAULT);
