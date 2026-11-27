# Application profile (P8): interactive shell + menu on the button.
#
# Build with:
#   idf.py -B build-app -DSDKCONFIG=build-app/sdkconfig \
#           -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.app" build
#   idf.py -B build-app -p COM6 flash
#
# Boot: Wi-Fi -> SSH -> shell on the terminal UART.
# Short press: suspend the shell, open the menu; leaving the menu resumes it.
# Long press (10 s): factory-reset confirmation.
# Hold at boot: open the menu instead of connecting.

CONFIG_ESPSERIALSSH_UART_SELFTEST=n
CONFIG_ESPSERIALSSH_UART_SOAK=n
CONFIG_ESPSERIALSSH_UART_MENU=n
CONFIG_ESPSERIALSSH_APP=y
CONFIG_ESPSERIALSSH_WIFI=y