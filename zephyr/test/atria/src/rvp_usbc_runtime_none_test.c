/* Copyright 2026 The ChromiumOS Authors
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 *
 * No-PDC test for board_get_pdc_for_port().
 *
 * Overlay: native_sim.overlay (CONFIG_TEST_ATRIA_RVP_USBC_RUNTIME_NONE=y)
 * Both C0 and C1 are fake-absent; C2=NULL.  All probes fail → NONE detected.
 * board_get_pdc_for_port() must return 0 with *dev = NULL for any port.
 */

#include "usbc/pdc_runtime_port_config.h"

#include "emul/emul_common_i2c.h"
#include "emul/emul_realtek_rts54xx_public.h"
#include "emul/emul_tps6699x.h"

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
		I2C_COMMON_EMUL_FAIL_ALL_REG);
	i2c_common_emul_set_write_fail_reg(
		emul_tps6699x_get_i2c_common_data(
			EMUL_DT_GET(DT_NODELABEL(pdc_ti_c1))),
		I2C_COMMON_EMUL_FAIL_ALL_REG);
#if CONFIG_USB_PD_PORT_MAX_COUNT > 2
	i2c_common_emul_set_write_fail_reg(
		emul_tps6699x_get_i2c_common_data(
			EMUL_DT_GET(DT_NODELABEL(pdc_ti_c2))),
		I2C_COMMON_EMUL_FAIL_ALL_REG);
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

ZTEST_SUITE(rvp_usbc_runtime_none, NULL, setup, NULL, NULL, NULL);

ZTEST(rvp_usbc_runtime_none, test_no_pdcs_detected)
{
	const struct device *dev;

	/* First call triggers discovery; all probes fail → NONE. */
	zassert_ok(board_get_pdc_for_port(0, &dev));
	zassert_is_null(dev);
}
