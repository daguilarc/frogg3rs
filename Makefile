# The firmware tests build on the host and need no Arm toolchain, so the
# toolchain check in config.mk is skipped for those goals.
ifneq ($(MAKECMDGOALS),firmware-test)
ifneq ($(MAKECMDGOALS),firmware-test-sanitize)
include src/mk/config.mk
endif
endif

LIBDAISY_DIR ?= External/libDaisy
DAISYSP_DIR ?= External/DaisySP
BOOT_BIN ?= $(LIBDAISY_DIR)/core/dsy_bootloader_v6_4-intdfu-2000ms.bin
DFU_UTIL ?= dfu-util
DFU_ID ?= ,0483:df11
INTERNAL_ADDRESS ?= 0x08000000

.PHONY: vendor-libs clean-vendor program-boot firmware-test firmware-test-sanitize

vendor-libs:
	$(MAKE) -C $(LIBDAISY_DIR) GCC_PATH="$(GCC_PATH)" AR="$(AR)" OPT="$(OPT_LEVEL) $(if $(filter 1,$(USE_LTO)),-flto)"
ifneq ($(filter 1,$(USE_DAISYSP) $(USE_DAISYSP_LGPL)),)
vendor-libs:
	$(MAKE) -C $(DAISYSP_DIR) GCC_PATH="$(GCC_PATH)" AR="$(AR)" OPT="$(OPT_LEVEL) $(if $(filter 1,$(USE_LTO)),-flto)"
endif

clean-vendor:
	$(MAKE) -C $(LIBDAISY_DIR) clean GCC_PATH="$(GCC_PATH)"
ifneq ($(filter 1,$(USE_DAISYSP) $(USE_DAISYSP_LGPL)),)
clean-vendor:
	$(MAKE) -C $(DAISYSP_DIR) clean GCC_PATH="$(GCC_PATH)"
endif

program-boot:
	$(DFU_UTIL) -a 0 -s $(INTERNAL_ADDRESS):leave -D $(BOOT_BIN) -d $(DFU_ID)

# Configures, builds, and runs the firmware DSP test suite under test/firmware.
firmware-test:
	cmake -S test/firmware -B test/firmware/build -DCMAKE_BUILD_TYPE=Release && cmake --build test/firmware/build -j2 && ctest --test-dir test/firmware/build --output-on-failure

# Same suite under AddressSanitizer + UndefinedBehaviorSanitizer, in a separate
# build dir so firmware-test is untouched. A sanitizer report fails the test.
# Apple clang 16 aborts at AddressSanitizer start-up on macOS 27, so prefer Homebrew LLVM when it is
# installed; it needs the SDK path because its default sysroot is missing.
SANITIZE_CXX ?= $(firstword $(wildcard /opt/homebrew/opt/llvm/bin/clang++) c++)
firmware-test-sanitize: export SDKROOT ?= $(shell xcrun --show-sdk-path 2>/dev/null)
firmware-test-sanitize:
	cmake -S test/firmware -B test/firmware/build-sanitize -DCMAKE_BUILD_TYPE=RelWithDebInfo -DFROGGERS_SANITIZE=ON -DCMAKE_CXX_COMPILER=$(SANITIZE_CXX) && cmake --build test/firmware/build-sanitize -j2 && ctest --test-dir test/firmware/build-sanitize --output-on-failure
