/* Copyright 2024 The ChromiumOS Authors
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "cros_cbi.h"
#include "ec_commands.h"
#include "hooks.h"
#include "keyboard_8042_sharedlib.h"
#include "keyboard_raw.h"
#include "keyboard_scan.h"

#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(kanix, LOG_LEVEL_INF);

/*
 * Keyboard function decided by FW config.
 */
test_export_static void kb_init(void)
{
	int ret;
	uint32_t val;

	ret = cros_cbi_get_fw_config(FW_KB_TYPE, &val);

	if (ret != 0) {
		LOG_ERR("Error retrieving CBI FW_CONFIG field %d", FW_KB_TYPE);
	}

	if (val == FW_KB_CA_FR) {
		/*
		 * Canadian French ANSI keyboard (US type),
		 *   \|:     0x0061->0x61->0x56
		 *   r-ctrl: 0xe014->0x14->0x1d
		 */
		uint16_t tmp = get_scancode_set2(4, 0);

		set_scancode_set2(4, 0, get_scancode_set2(2, 7));
		set_scancode_set2(2, 7, tmp);
	}
}
DECLARE_HOOK(HOOK_INIT, kb_init, HOOK_PRIO_POST_FIRST);

/*
 * We have total 30 pins for keyboard connecter {-1, -1} mean
 * the N/A pin that don't consider it and reserve index 0 area
 * that we don't have pin 0.
 */
const int keyboard_factory_scan_pins[][2] = {
	{ -1, -1 }, { -1, -1 }, { -1, -1 }, { -1, -1 }, { 0, 3 }, { 11, 1 },
	{ 2, 1 },   { 2, 0 },	{ 1, 7 },   { 1, 6 },	{ 1, 5 }, { 1, 4 },
	{ 1, 3 },   { 1, 2 },	{ 1, 1 },   { 1, 0 },	{ 0, 7 }, { 0, 6 },
	{ 0, 5 },   { 0, 4 },	{ 8, 2 },   { 8, 3 },	{ 2, 2 }, { 2, 3 },
	{ 2, 4 },   { 2, 5 },	{ 2, 6 },   { 2, 7 },	{ 3, 0 }, { 3, 1 },
	{ -1, -1 }, { -1, -1 },
};
const int keyboard_factory_scan_pins_used =
	ARRAY_SIZE(keyboard_factory_scan_pins);

static void md_monitor(void)
{

	uint8_t *p;
	uint8_t *p2;

	p = (uint8_t *)(0x400c3019);
	p2 = (uint8_t *)(0x400c301A);
	LOG_ERR("0x400c3019 = 0x%02x ", *p);
	LOG_ERR("0x400c301A = 0x%02x ", *p2);
	//*p = 0x00;

}
DECLARE_HOOK(HOOK_SECOND, md_monitor, HOOK_PRIO_DEFAULT);

