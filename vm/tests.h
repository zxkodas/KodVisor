// What the test files share.
#ifndef TESTS_H
#define TESTS_H

#include <stdio.h>

extern int checks, failures;

#define CHECK(actual, expected)                                               \
    do {                                                                      \
        unsigned long long a = (actual), e = (expected);                      \
        checks++;                                                             \
        if (a != e) {                                                         \
            failures++;                                                       \
            printf("FAILED  %s:%d  %s is 0x%llX, expected 0x%llX\n",          \
                   __FILE__, __LINE__, #actual, a, e);                        \
        }                                                                     \
    } while (0)

void test_options(void); // in tests_options.c
void test_battery(void); // in tests_battery.c
void test_devices(void); // in tests_devices.c
void test_bios(void); // in tests_bios.c
void test_pci(void); // in tests_pci.c
void test_power(void); // in tests_power.c
void test_acpi(void); // in tests_power.c
void test_lapic(void); // in tests_lapic.c
void test_flash(void); // in tests_flash.c
void test_disk(void); // in tests_disk.c
void test_cd(void); // in tests_cd.c
void test_dma(void); // in tests_dma.c
void test_ahci(void); // in tests_ahci.c
void test_keyboard(void); // in tests_keyboard.c
void test_mouse(void); // in tests_mouse.c
void test_vga(void); // in tests_vga.c
void test_vga_modes(void); // in tests_vga_modes.c
void test_vga_planar(void); // in tests_vga_planar.c
void test_network(void); // in tests_network.c
void test_intel_card(void); // in tests_intel_card.c
void test_internet(void); // in tests_nat.c
void test_tcp(void); // in tests_tcp.c
void test_nat_tcp(void); // in tests_nat_tcp.c

#endif
