/* What ml_derp.c needs of ESP-IDF, for tests/microlink_derp_harness.c. Waits are 20 times as short. */
#pragma once
#define CONFIG_ML_MAX_PEERS 4
#define CONFIG_ML_DERP_REGION 9
#define CONFIG_ML_UDP_RX_TASK_PRIO 7
#define CONFIG_ML_H2_BUFFER_SIZE_KB 1
#define CONFIG_ML_JSON_BUFFER_SIZE_KB 1
#define CONFIG_ML_DERP_VERIFY_CERT 1
