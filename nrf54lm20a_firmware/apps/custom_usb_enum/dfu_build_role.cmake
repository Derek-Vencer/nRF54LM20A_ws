# Sysbuild passes arbitrary image-prefixed cache parameters through its
# sysbuild_cache target, which is created inside find_package(Zephyr).
# Our feature options decide overlays and Kconfig fragments BEFORE that call.
# Use a command-scoped role from build.sh rather than reading the late cache.
# This module is included after option() and before any feature-dependent logic.
if(SYSBUILD)
  if(NOT "$ENV{NRF54LM20A_DFU_BUILD_ROLE}" STREQUAL "1" OR
     NOT "$ENV{NRF54LM20A_USB_DFU_TEST_ENABLE}" STREQUAL "1")
    message(FATAL_ERROR "Use scripts/build.sh custom-usb-dfu-debug with explicit DFU test enable")
  endif()
  if("$ENV{NRF54LM20A_BUILD_SKU}" STREQUAL "JP_WIRELESS")
    if(NOT "$ENV{NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE}" STREQUAL "1")
      message(FATAL_ERROR "Wireless DFU requires explicit input diagnostic enable")
    endif()
    set(NRF54LM20A_WIRELESS_INPUT_LAB ON)
    foreach(feature IN ITEMS USB_ENUM_HS USB_DEBUG RAW_API USB_DFU)
      set(NRF54LM20A_${feature} ON)
    endforeach()
    if("$ENV{NRF54LM20A_WIRELESS_FULL_TEST_ENABLE}" STREQUAL "1")
      set(NRF54LM20A_WIRELESS_FULL ON)
      foreach(feature IN ITEMS MATRIX_GPIO ENCODER_GPIO KEYMAP_HID KEYMAP_STORAGE ENCODER_REMAP)
        set(NRF54LM20A_${feature} ON)
      endforeach()
      message(STATUS "[DFU_CONFIG] Wireless JP full USB keyboard; signed DFU")
    else()
      message(STATUS "[DFU_CONFIG] Wireless input and signed DFU only")
    endif()
  else()
    foreach(feature IN ITEMS USB_ENUM_HS USB_DEBUG MATRIX_GPIO ENCODER_GPIO
        KEYMAP_HID RAW_API KEYMAP_STORAGE ENCODER_REMAP USB_DFU)
      set(NRF54LM20A_${feature} ON)
    endforeach()
    message(STATUS "[DFU_CONFIG] Sysbuild full keyboard role: all nine features ON before Zephyr")
  endif()
elseif("$ENV{NRF54LM20A_DFU_BUILD_ROLE}" STREQUAL "1" OR NRF54LM20A_USB_DFU)
  message(FATAL_ERROR "DFU role requires MCUboot sysbuild; use scripts/build.sh custom-usb-dfu-debug")
endif()
