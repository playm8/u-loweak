TARGET = U-Loweak
CPP_SOURCES = src/main.cpp
LIBDAISY_DIR ?= ../../libDaisy
DAISYSP_DIR ?= ../../DaisySP
OPT = -O2
# Default: an app for the Daisy bootloader (it runs from RAM).
# "make APP_TYPE=BOOT_NONE" builds a classic image to flash directly, without the bootloader.
APP_TYPE ?= BOOT_SRAM
SYSTEM_FILES_DIR = $(LIBDAISY_DIR)/core
include $(SYSTEM_FILES_DIR)/Makefile
