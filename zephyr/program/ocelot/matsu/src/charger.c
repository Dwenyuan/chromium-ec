/* Copyright 2024 The ChromiumOS Authors
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "battery.h"
#include "battery_fuel_gauge.h"
#include "charge_manager.h"
#include "charger.h"
#include "util.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(rex, LOG_LEVEL_INF);

__override int board_get_leave_safe_mode_delay_ms(void)
{
	return 2000;
}
