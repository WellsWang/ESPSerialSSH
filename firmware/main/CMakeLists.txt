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
    "menu.c"
    "menu_port.c"
    "term_profile.c"
    "term_input.c"
    "term_strap.c"
    "term_probe.c"
    "wifi_util.c"
    "wifi_manager.c"
    "vt100.c"
    "vt100_charset.c"
    "ssh_util.c"
    "ssh_client.c"
    "ssh_session.c"
    "logbuf.c"
)

# The test files pull in NVS and FreeRTOS, so only build them when the matching
# test mode is enabled. The pure parts stay portable enough to compile on a PC
# with any C99 compiler.
if(CONFIG_ESPSERIALSSH_CONFIG_SELFTEST)
    list(APPEND srcs "config_test.c")
endif()

if(CONFIG_ESPSERIALSSH_MENU_SELFTEST)
    list(APPEND srcs "menu_test.c" "wifi_test.c" "vt100_test.c" "ssh_test.c"
         "term_profile_test.c" "term_input_test.c")
endif()

if(CONFIG_ESPSERIALSSH_SSH_SELFTEST)
    list(APPEND srcs "ssh_selftest.c")
endif()

idf_component_register(SRCS ${srcs} INCLUDE_DIRS ".")