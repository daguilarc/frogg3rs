cmake_minimum_required(VERSION 3.16)
project(froggers_firmware_tests CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# AddressSanitizer + UndefinedBehaviorSanitizer for the host tests. Off by
# default; `make firmware-test-sanitize` turns it on in its own build dir.
# UB reports abort (-fno-sanitize-recover=undefined) so ctest sees a failure.
option(FROGGERS_SANITIZE "Build the firmware tests with ASan + UBSan" OFF)
if(FROGGERS_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

set(CORE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../src/core")

function(add_firmware_test name)
    add_executable(${name} ${ARGN})
    target_include_directories(${name} PRIVATE "${CORE_DIR}")
    target_compile_definitions(${name} PRIVATE FROGGERS_TEST_INSTRUMENTATION)
endfunction()

# This target asserts the Daisy firmware's DSP directly out of src/core, with
# only src/core on the include path, so it compiles with nothing else in the
# repository present.

add_firmware_test(EngineDeterminism_test EngineDeterminism_test.cpp)
add_firmware_test(ModMgr_test ModMgr_test.cpp)
add_firmware_test(Parameter_fuego_test Parameter_fuego_test.cpp)
add_firmware_test(DspModules_test DspModules_test.cpp)
add_firmware_test(Page_test Page_test.cpp)
add_firmware_test(DelayMappings_test DelayMappings_test.cpp)
add_firmware_test(DelayText_test DelayText_test.cpp)
add_firmware_test(MorphDelay_conventional_test MorphDelay_conventional_test.cpp)
add_firmware_test(MorphDelay_diffuser_test MorphDelay_diffuser_test.cpp)
add_firmware_test(MorphDelay_granular_test MorphDelay_granular_test.cpp)
add_firmware_test(MorphDelay_robustness_test MorphDelay_robustness_test.cpp)
# The granular test exports listening WAVs here (gitignored).
target_compile_definitions(MorphDelay_granular_test PRIVATE
    FROGGERS_TEST_OUT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/out")

# Guitar's Delay page inside the engine: the engine is compiled as the Guitar variant.
add_firmware_test(DelayPage_test DelayPage_test.cpp)
target_compile_definitions(DelayPage_test PRIVATE FROGGERS_VARIANT_GUITAR=1)

# The external input's level and gate, on Guitar because that is the variant carrying it dry.
add_firmware_test(ExternalInputLevel_test ExternalInputLevel_test.cpp)
target_compile_definitions(ExternalInputLevel_test PRIVATE FROGGERS_VARIANT_GUITAR=1)

# One binary, both variants: each variant's engine is a separate translation
# unit because the variant is a build-time define, and asserting them together
# is what stops an edit to one silently moving the other.
add_firmware_test(RefreshGate_test RefreshGate_test.cpp)
add_firmware_test(VariantMix_test
    VariantMix_test.cpp
    VariantMix_solo.cpp
    VariantMix_guitar.cpp)

enable_testing()
add_test(NAME EngineDeterminism_test COMMAND EngineDeterminism_test)
add_test(NAME ModMgr_test COMMAND ModMgr_test)
add_test(NAME RefreshGate_test COMMAND RefreshGate_test)
add_test(NAME VariantMix_test COMMAND VariantMix_test)
add_test(NAME DelayPage_test COMMAND DelayPage_test)
add_test(NAME ExternalInputLevel_test COMMAND ExternalInputLevel_test)
add_test(NAME Parameter_fuego_test COMMAND Parameter_fuego_test)
add_test(NAME DspModules_test COMMAND DspModules_test)
add_test(NAME Page_test COMMAND Page_test)
add_test(NAME DelayMappings_test COMMAND DelayMappings_test)
add_test(NAME DelayText_test COMMAND DelayText_test)
add_test(NAME MorphDelay_conventional_test COMMAND MorphDelay_conventional_test)
add_test(NAME MorphDelay_diffuser_test COMMAND MorphDelay_diffuser_test)
add_test(NAME MorphDelay_granular_test COMMAND MorphDelay_granular_test)
add_test(NAME MorphDelay_robustness_test COMMAND MorphDelay_robustness_test)
