add_executable(pio_handshake_test
    main.c
)

pico_generate_pio_header(pio_handshake_test ${CMAKE_CURRENT_LIST_DIR}/handshake.pio)

target_link_libraries(pio_handshake_test
    pico_stdlib
    hardware_pio
)

pico_enable_stdio_usb(pio_handshake_test 1)
pico_enable_stdio_uart(pio_handshake_test 0)

pico_add_extra_outputs(pio_handshake_test)
