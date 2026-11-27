set(srcs
    "main.c"
    "ring_buffer.c"
    "terminal_uart.c"
    "board_button.c"
    "board_led.c"
    "uart_selftest.c"
    "uart_soak.c"
    "config.c"
    "config_store.c"
)

# The test file pulls in NVS and FreeRTOS, so only build it when the test mode
# is enabled. It stays portable enough to compile on a PC with any C99 compiler.
if(CONFIG_ESPSERIALSSH_CONFIG_SELFTEST)
    list(APPEND srcs "config_test.c")
endif()

idf_component_register(SRCS ${srcs} INCLUDE_DIRS ".")