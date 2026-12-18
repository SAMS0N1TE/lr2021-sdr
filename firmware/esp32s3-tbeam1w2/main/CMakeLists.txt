idf_component_register(SRCS "main.c" "radio.c" "board.c" "board_profile.c"
    "../../../src/lr2021_iq.c" "../../../src/lr2021_iq_dev.c" "../../../src/lr2021_iq_tx.c"
    "../../../src/lr2021_bridge.c" "../../../src/lr2021_bridge_server.c"
    INCLUDE_DIRS "." "../../../include"
    REQUIRES esp_driver_usb_serial_jtag vfs esp_driver_spi esp_driver_gpio esp_driver_i2c esp_timer nvs_flash)
# Output queue in internal RAM: 64 slots (128 do not fit the S3's DRAM); a PSRAM
# spool in main.c absorbs USB stalls.
target_compile_definitions(${COMPONENT_LIB} PRIVATE LR2021_BRIDGE_SLOTS=64u)
