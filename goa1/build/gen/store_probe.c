/* tools/build.py store_probe: app.h's store places as the device's compiler sees them (store_values) */
#include <stdint.h>
#include "plat.h"
#include "app.h"
#ifdef APP_STORE_MAP
const uint32_t fm1b_probe_map[] = APP_STORE_MAP;
#endif
const uint32_t fm1b_probe_area[] = {PLAT_DATA_LO, PLAT_DATA_HI,
#ifdef APP_STORE_POOL
    1u, APP_STORE_POOL_BASE, APP_STORE_POOL_N, APP_STORE_POOL_OLD, APP_STORE_POOL_OBJ0, APP_STORE_POOL_OBJN};
#else
    0u, 0u, 0u, 0u, 0u, 0u};
#endif
