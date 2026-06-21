idf_component_register(
    SRCS "main.c" "ble_tof.c"
    INCLUDE_DIRS "."
    REQUIRES driver bt vl53l0x
)
