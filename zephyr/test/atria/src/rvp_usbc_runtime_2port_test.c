/* Copyright 2026 The ChromiumOS Authors
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 *
 * 2-port test for board_get_pdc_for_port().
 *
 * Overlay: native_sim.overlay (ATRIA_2PORT)
 * Only C0 and C1 emulators present; USB_PD_PORT_MAX_COUNT=2 so DEV_PDC_C2_TI
 * is NULL and probe_pdc_chip(NULL) returns false immediately.
 * Expected discovery result: DUAL_TI.
 *
 * A single ZTEST covers all port queries so the first call always triggers a
 * fresh discover_tcss_modules() run.
 */

#include "usbc/pdc_runtime_port_config.h"

#include "emul/emul_common_i2c.h"
#include "emul/emul_realtek_rts54xx_public.h"
#include "emul/emul_tps6699x.h"

#include <errno.h>

#include <zephyr/devicetree.h>
#include <zephyr/drivers/emul.h>
#include <zephyr/ztest.h>

extern void reset_pdc_discovery_for_test(void);

static void *setup(void)
{
	/* Configure PDC emulators with i2c failure injection */
	i2c_common_emul_set_write_fail_reg(
		emul_tps6699x_get_i2c_common_data(
			EMUL_DT_GET(DT_NODELABEL(pdc_ti_c0))),
		I2C_COMMON_EMUL_NO_FAIL_REG);
	i2c_common_emul_set_write_fail_reg(
		emul_tps6699x_get_i2c_common_data(
			EMUL_DT_GET(DT_NODELABEL(pdc_ti_c1))),
		I2C_COMMON_EMUL_NO_FAIL_REG);
#if CONFIG_USB_PD_PORT_MAX_COUNT > 2
	i2c_common_emul_set_write_fail_reg(
		emul_tps6699x_get_i2c_common_data(
			EMUL_DT_GET(DT_NODELABEL(pdc_ti_c2))),
		I2C_COMMON_EMUL_NO_FAIL_REG);
#endif
	i2c_common_emul_set_write_fail_reg(
		rts5453p_emul_get_i2c_common_data(
			EMUL_DT_GET(DT_NODELABEL(pdc_rtk_c0))),
		I2C_COMMON_EMUL_FAIL_ALL_REG);
	i2c_common_emul_set_write_fail_reg(
		rts5453p_emul_get_i2c_common_data(
			EMUL_DT_GET(DT_NODELABEL(pdc_rtk_c1))),
		I2C_COMMON_EMUL_FAIL_ALL_REG);
#if CONFIG_USB_PD_PORT_MAX_COUNT > 2
	i2c_common_emul_set_write_fail_reg(
		rts5453p_emul_get_i2c_common_data(
			EMUL_DT_GET(DT_NODELABEL(pdc_rtk_c2))),
		I2C_COMMON_EMUL_FAIL_ALL_REG);
#endif
	reset_pdc_discovery_for_test();
	return NULL;
}

ZTEST_SUITE(rvp_usbc_runtime_2port, NULL, setup, NULL, NULL, NULL);

/**
 * First call triggers discovery; C2=NULL so probe_pdc_chip(NULL) returns
 * false immediately.  DUAL_TI is detected.  Both valid ports are verified,
 * then an out-of-range port exercises the DUAL_TI switch break.
 */
ZTEST(rvp_usbc_runtime_2port, test_all_ports)
{
	const struct device *dev;

	zassert_ok(board_get_pdc_for_port(0, &dev));
	zassert_equal(DEVICE_DT_GET(DT_NODELABEL(pdc_ti_c0)), dev);

	zassert_ok(board_get_pdc_for_port(1, &dev));
	zassert_equal(DEVICE_DT_GET(DT_NODELABEL(pdc_ti_c1)), dev);

	/* Port 2 has no match in the DUAL_TI switch case → -ENOENT. */
	zassert_equal(-ENOENT, board_get_pdc_for_port(2, &dev));
	zassert_is_null(dev);
}
