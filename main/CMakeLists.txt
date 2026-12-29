idf_component_register(
SRCS
    "./BitForgeHal/src/adc.c"
    "./BitForgeHal/src/i2c_bitforge.c"
    "main.c"
    "plugin_runtime.c"
    "setup_ble.c"
    "./NvsManager/src/nvs_config.c"
    "./HMI/src/input.c"
    "system.c"
    "time_sync.c"
    "work_queue.c"
    "./NvsManager/src/nvs_device.c"
    "./http_server/http_server.c"
    "./http_server/plugin_api.c"
    "./http_server/handler_ota_github.c"
    "./self_test/self_test.c"
    "./tasks/stratum_task.c"
    "./tasks/stratum_v2_client.c"
    "./tasks/create_jobs_task.c"
    "./tasks/asic_task.c"
    "./tasks/asic_result_task.c"
    "./tasks/power_management_task.c"
    "./tasks/hashrate_monitor_task.c"
    "./ThermalMonitoring/src/EMC2101.c"
    "./ThermalMonitoring/src/ThermalMonitoring.c"
    "./ThermalMonitoring/src/PAC9544.c"
    "./power/TPS546.c"
    "./power/INA260.c"
    "./power/power.c"
    "./power/vcore.c"
    "./power/asic_reset.c"

INCLUDE_DIRS
    "."
    "tasks"
    "http_server"
    "self_test"
    "../components/asic/include"
    "../components/connect/include"
    "../components/dns_server/include"
    "../components/stratum/include"
    "../components/stratum_v2/include"
    "BitForgeHal/inc"
    "ThermalMonitoring/inc"
    "HMI/inc"
    "NvsManager/inc"
    "power"

PRIV_REQUIRES
    "app_update"
    "esp_driver_gpio"
    "esp_adc"
    "esp_app_format"
    "esp_event"
    "esp_http_client"
    "esp_http_server"
    "esp_netif"
    "esp_psram"
    "esp_timer"
    "esp_wifi"
    "nvs_flash"
    "esp_partition"
    "spi_flash"
    "spiffs"
    "vfs"
    "esp_driver_i2c"
    "esp-tls"
    "mbedtls"
    "tcp_transport"
    "bt"

EMBED_FILES
    "http_server/recovery_page.html"
    "http_server/ap_page.html"
)

# The Lua heap budget doesn't bound recursive descent on the task stack.
idf_component_get_property(lua_lib espressif__lua COMPONENT_LIB)
target_compile_definitions(${lua_lib} PRIVATE LUAI_MAXCCALLS=16)

set(WEB_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/http_server/forge-os")

if("$ENV{GITHUB_ACTIONS}" STREQUAL "true")
    message(STATUS "Running on GitHub Actions. Web ui will be prebuilt.")

    spiffs_create_partition_image(www ${WEB_SRC_DIR}/dist/forge-os FLASH_IN_PROJECT)
else()
    find_program(NPM_EXECUTABLE npm)
    if(NOT NPM_EXECUTABLE AND NOT EXISTS ${WEB_SRC_DIR}/dist)
        message(FATAL_ERROR "npm is not found! Please install it to proceed.")
    endif()

    ExternalProject_Add(
        web_ui_dist
        PREFIX ${CMAKE_BINARY_DIR}/web_ui_dist
        SOURCE_DIR ${WEB_SRC_DIR}
        DOWNLOAD_COMMAND ""
        CONFIGURE_COMMAND
            ${NPM_EXECUTABLE} ci
        USES_TERMINAL_BUILD true
        BUILD_COMMAND
            ${NPM_EXECUTABLE} run build
        INSTALL_COMMAND ""
        BUILD_ALWAYS OFF
        BUILD_IN_SOURCE TRUE
        BUILD_BYPRODUCTS
            "${WEB_SRC_DIR}/dist/forge-os/index.html"
    )

    add_dependencies(${COMPONENT_LIB} web_ui_dist)

    spiffs_create_partition_image(www ${WEB_SRC_DIR}/dist/forge-os FLASH_IN_PROJECT DEPENDS web_ui_dist)
endif()
