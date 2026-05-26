# I2C Failure Injection Implementation for Atria Runtime Tests

## Goal
Replace the fake-absent-pdc driver approach with I2C failure injection to create more realistic tests that validate actual I2C probe logic instead of relying on conditional DTS compilation.

## Key Changes

### 1. Emulator Driver Updates
**Problem**: Zephyr's `DT_INST_FOREACH_STATUS_OKAY` macro cannot handle multiple instances of the same compatible string all with status="okay".

**Solution**: Manually instantiate up to 3 instances using conditional checks:

**emul/emul_realtek_rts54xx.c**:
```c
/* Manual instantiation for each instance to support multiple nodes */
#if DT_NODE_HAS_STATUS(DT_DRV_INST(0), okay)
RTS5453P_EMUL_DEFINE(0)
#endif

#if DT_NODE_HAS_STATUS(DT_DRV_INST(1), okay)
RTS5453P_EMUL_DEFINE(1)
#endif

#if DT_NODE_HAS_STATUS(DT_DRV_INST(2), okay)
RTS5453P_EMUL_DEFINE(2)
#endif
```

**emul/emul_tps6699x.c**: Same pattern for TPS6699x instances.

### 2. Device Tree Overlay
**test/atria/boards/native_sim.overlay**:
- All 6 PDC nodes (3 RTK + 3 TI) are now always defined unconditionally
- Matches real hardware platform configuration (see atriarvp-rtk/rvp_pd.dtsi)
- Removed all fake-absent-pdc nodes
- I2C failure injection controls which nodes respond to probes

### 3. Test File Updates
All 8 test files now include setup functions that configure I2C failure injection:

**Pattern**:
```c
#include "emul/emul_realtek_rts54xx_public.h"
#include "emul/emul_tps6699x.h"

static void *setup(void)
{
	/* Allow specific nodes to respond */
	i2c_common_emul_set_read_fail_reg(
		emul_tps6699x_get_i2c_common_data(
			EMUL_DT_GET(DT_NODELABEL(pdc_ti_c0))),
		I2C_COMMON_EMUL_NO_FAIL_REG);  // This node responds
	
	/* Block specific nodes */
	i2c_common_emul_set_read_fail_reg(
		rts5453p_emul_get_i2c_common_data(
			EMUL_DT_GET(DT_NODELABEL(pdc_rtk_c0))),
		I2C_COMMON_EMUL_FAIL_ALL_REG);  // This node fails probe
	
	return NULL;
}

ZTEST_SUITE(test_name, NULL, setup, NULL, NULL, NULL);
```

**Test configurations**:
- **none**: All 6 PDCs fail I2C probes
- **2port**: TI C0+C1 respond, all others fail
- **3port**: TI C0+C1+C2 respond, RTK all fail
- **c0only**: TI C0 responds, all others fail
- **unsupported**: TI C0+C2 respond (invalid combo), all others fail
- **c0rtk**: RTK C0 responds, all others fail
- **dual_rtk**: RTK C0+C1 respond, all others fail
- **three_rtk**: RTK C0+C1+C2 respond, TI all fail

### 4. Removed Files/Config
- Removed `CONFIG_EMUL_FAKE_ABSENT_PDC` from emul/Kconfig
- Removed `emul_fake_absent_pdc.c` reference from emul/CMakeLists.txt
- File `emul/emul_fake_absent_pdc.c` is no longer used
- Binding `zephyr/dts/bindings/test/cros,fake-absent-pdc.yaml` is no longer used

## Benefits
1. **More realistic testing**: Tests the actual I2C probe path that would be used in production
2. **Matches hardware**: Device tree structure matches real platform (all nodes always defined)
3. **Better coverage**: Validates actual driver I2C communication failure handling
4. **Cleaner**: No need for fake-absent driver that exists only to fail probes

## Technical Details

### I2C Failure Injection API
The emulator's I2C common layer provides:
- `I2C_COMMON_EMUL_NO_FAIL_REG` (0): Allow all I2C operations
- `I2C_COMMON_EMUL_FAIL_ALL_REG` (0xFFFF): Fail all I2C operations

These are set via `i2c_common_emul_set_read_fail_reg()` which configures the emulator to NAK I2C transfers at specific register addresses (or all registers).

### Zephyr Device Tree Instance Handling
The manual instantiation workaround was necessary because:
1. Zephyr assigns instance numbers (0, 1, 2...) to each compatible string
2. `DT_INST_FOREACH_STATUS_OKAY` iterates these instances
3. When multiple nodes share the same compatible, the macro expansion can fail
4. Manual checks with `DT_NODE_HAS_STATUS(DT_DRV_INST(n), okay)` allow selective instantiation

This approach works because:
- The test overlay controls which instances exist (via conditional C2 definitions)
- The emulator code safely checks each potential instance
- Only existing instances get instantiated
