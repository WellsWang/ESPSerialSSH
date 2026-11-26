idf_component_register(
    SRCS
        "main.c"
        "ring_buffer.c"
        "terminal_uart.c"
        "board_button.c"
        "uart_selftest.c"
        "uart_soak.c"
    INCLUDE_DIRS "."
)
