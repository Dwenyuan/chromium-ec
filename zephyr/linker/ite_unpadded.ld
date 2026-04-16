#include <zephyr/linker/linker-tool.h>

.rom_unpadded (NOLOAD) :
{
	/* Calculate unpadded flash footprint */
	. += __ilm_flash_start - __rom_region_start;
} > ROM_UNPADDED

.ram_unpadded (NOLOAD) :
{
	/* Calculate unpadded RAM footprint (ILM + BSS/Data + the h2ram pool itself) */
#ifdef CONFIG_ESPI_IT8XXX2
	. += (__data_region_end - CONFIG_SRAM_BASE_ADDRESS) + _h2ram_pool_size;
#else
	. += (__data_region_end - CONFIG_SRAM_BASE_ADDRESS);
#endif
} > RAM_UNPADDED