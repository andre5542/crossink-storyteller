# "Other firmware" (src/network/OtherFirmware*.cpp) against the real flasher
# and boot switch, on a RAM flash with the X3/X4 partition layout. Set
# EENK_FIRMWARE=/path/to/x3x4-firmware.bin to also run it on a real eenk image.
find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)
add_executable(OtherFirmwareTest OtherFirmwareTest.cpp
  ${REPO_ROOT}/src/network/OtherFirmware.cpp
  ${REPO_ROOT}/src/network/OtherFirmwareInfo.cpp
  ${REPO_ROOT}/src/network/OtherFirmwareDevice.cpp
  ${REPO_ROOT}/src/network/OtherFirmwareShim.cpp
  ${REPO_ROOT}/src/network/FirmwareFlasher.cpp
  ${REPO_ROOT}/src/network/FirmwareBoardTag.cpp
  ${REPO_ROOT}/src/network/OtaBootSwitch.cpp)
target_include_directories(OtherFirmwareTest PRIVATE stubs
  ${REPO_ROOT}/test/firmware_flash_integrity/stubs
  ${REPO_ROOT}/test/ota_boot_switch/stubs
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/src/network)
target_compile_definitions(OtherFirmwareTest PRIVATE CONFIG_IDF_FIRMWARE_CHIP_ID=5 FREEINK_DEVICE_X3=1)
target_compile_options(OtherFirmwareTest PRIVATE -Wall -Wextra -Wno-deprecated-declarations)
target_link_libraries(OtherFirmwareTest PRIVATE GTest::gtest_main OpenSSL::Crypto ZLIB::ZLIB)
gtest_discover_tests(OtherFirmwareTest)
