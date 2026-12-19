#ifndef MAIN_NVS_CONFIG_H
#define MAIN_NVS_CONFIG_H

#include <stdint.h>

#include "esp_err.h"

// Max length 15

#define NVS_CONFIG_WIFI_SSID "wifissid"
#define NVS_CONFIG_WIFI_PASS "wifipass"
#define NVS_CONFIG_HOSTNAME "hostname"
#define NVS_CONFIG_STRATUM_URL "stratumurl"
#define NVS_CONFIG_STRATUM_PORT "stratumport"
#define NVS_CONFIG_FALLBACK_STRATUM_URL "fbstratumurl"
#define NVS_CONFIG_FALLBACK_STRATUM_PORT "fbstratumport"
#define NVS_CONFIG_STRATUM_USER "stratumuser"
#define NVS_CONFIG_STRATUM_PASS "stratumpass"
#define NVS_CONFIG_FALLBACK_STRATUM_USER "fbstratumuser"
#define NVS_CONFIG_FALLBACK_STRATUM_PASS "fbstratumpass"
#define NVS_CONFIG_STRATUM_TLS "stratumtls"
#define NVS_CONFIG_STRATUM_CERT "stratumcert"
#define NVS_CONFIG_FALLBACK_STRATUM_TLS "fbstratumtls"
#define NVS_CONFIG_FALLBACK_STRATUM_CERT "fbstratumcert"
#define NVS_CONFIG_STRATUM_PROTOCOL "stratumproto"
#define NVS_CONFIG_FALLBACK_STRATUM_PROTOCOL "fbstratumproto"
#define NVS_CONFIG_STRATUM_SV2_CHANNEL "sv2channel"
#define NVS_CONFIG_FALLBACK_STRATUM_SV2_CHANNEL "fbsv2channel"
#define NVS_CONFIG_STRATUM_SV2_AUTH_KEY "sv2authkey"
#define NVS_CONFIG_FALLBACK_STRATUM_SV2_AUTH_KEY "fbsv2authkey"
#define NVS_CONFIG_STRATUM_SV2_REQUIRE_AUTH "sv2reqauth"
#define NVS_CONFIG_FALLBACK_STRATUM_SV2_REQUIRE_AUTH "fbsv2reqauth"
#define NVS_CONFIG_POOL_MODE "poolmode"
#define NVS_CONFIG_POOL_BALANCE "poolbalance"
#define NVS_CONFIG_ASIC_FREQ "asicfrequency"
#define NVS_CONFIG_ASIC_VOLTAGE "asicvoltage"
#define NVS_CONFIG_ASIC_MODEL "asicmodel"
#define NVS_CONFIG_DEVICE_MODEL "devicemodel"
#define NVS_CONFIG_AUTO_FAN_SPEED "autofanspeed"
#define NVS_CONFIG_FAN_SPEED "fanspeed"
#define NVS_CONFIG_BEST_DIFF "bestdiff"
#define NVS_CONFIG_BLOCKS_FOUND "blocksfound"
#define NVS_CONFIG_BLOCK_HASH "blockhash"
#define NVS_CONFIG_BLOCK_PARENT "blockparent"
#define NVS_CONFIG_BLOCK_TIME "blocktime"
#define NVS_CONFIG_BLOCK_STATUS "blockstatus"
#define NVS_CONFIG_PRODUCTION_TEST "productiontest"
#define NVS_CONFIG_OVERHEAT_MODE "overheat_mode"
#define NVS_CONFIG_OVERCLOCK_ENABLED "oc_enabled"
#define NVS_CONFIG_LED_BLINK "ledblink"
#define NVS_CONFIG_SWARM "swarmconfig"
#define NVS_CONFIG_NTP_SERVER "ntpserver"
#define NVS_CONFIG_TIMEZONE "timezone"

char * nvs_config_get_string(const char * key, const char * default_value);
void nvs_config_set_string(const char * key, const char * default_value);
uint16_t nvs_config_get_u16(const char * key, const uint16_t default_value);
esp_err_t nvs_config_set_u16(const char * key, const uint16_t value);
uint64_t nvs_config_get_u64(const char * key, const uint64_t default_value);
void nvs_config_set_u64(const char * key, const uint64_t value);
uint32_t nvs_config_get_generation(void);

#endif // MAIN_NVS_CONFIG_H
