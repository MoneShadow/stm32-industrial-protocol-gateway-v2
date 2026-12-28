cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME gateway-f407)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# 设置 三方目录 目录
set(Third_Party_Dir "${CMAKE_CURRENT_SOURCE_DIR}/Third_Party")

# 借用三方的 .cmake
include(${Third_Party_Dir}/LwIP/src/Filelists.cmake)

# 设置 FreeRTOS 源文件
set(FreeRTOS_Src
    ${Third_Party_Dir}/FreeRTOS/source/croutine.c
    ${Third_Party_Dir}/FreeRTOS/source/event_groups.c
    ${Third_Party_Dir}/FreeRTOS/source/list.c
    ${Third_Party_Dir}/FreeRTOS/source/queue.c
    ${Third_Party_Dir}/FreeRTOS/source/stream_buffer.c
    ${Third_Party_Dir}/FreeRTOS/source/tasks.c
    ${Third_Party_Dir}/FreeRTOS/source/timers.c
    ${Third_Party_Dir}/FreeRTOS/portable/MemMang/heap_4.c
    ${Third_Party_Dir}/FreeRTOS/portable/ARM_CM4F/port.c
)

# 设置 LwIP 源文件
set(LwIP_Src
    ${lwipnetif_SRCS}
    ${lwipapi_SRCS}
    ${lwipcore_SRCS}
    ${lwipcore4_SRCS}
)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user sources here
    ${CMAKE_SOURCE_DIR}/LWIP/App/lwip.c
    ${CMAKE_SOURCE_DIR}/LWIP/Target/ethernetif.c
    ${CMAKE_SOURCE_DIR}/LWIP/Target/sys_arch.c
    ${CMAKE_SOURCE_DIR}/Drivers/BSP/Components/lan8742/lan8742.c
    ${CMAKE_SOURCE_DIR}/bsp/can_port.c
    ${CMAKE_SOURCE_DIR}/bsp/net_port.c
    ${CMAKE_SOURCE_DIR}/app/app_init.c
    ${CMAKE_SOURCE_DIR}/app/app_tasks.c
    ${CMAKE_SOURCE_DIR}/gateway/command_manager.c
    ${CMAKE_SOURCE_DIR}/gateway/device_model.c
    ${CMAKE_SOURCE_DIR}/gateway/gateway.c
    ${CMAKE_SOURCE_DIR}/gateway/gateway_modbus.c
    ${CMAKE_SOURCE_DIR}/gateway/gateway_can.c
    ${CMAKE_SOURCE_DIR}/protocol/can_app.c
    ${CMAKE_SOURCE_DIR}/protocol/modbus_tcp.c
    ${CMAKE_SOURCE_DIR}/protocol/modbus_pdu.c
    # updata
    ${CMAKE_SOURCE_DIR}/updata/uart_printf.c
    ${CMAKE_SOURCE_DIR}/updata/bsp/flash.c
    ${CMAKE_SOURCE_DIR}/updata/bsp/metadata.c
    ${CMAKE_SOURCE_DIR}/updata/bsp/w25q64.c
    ${CMAKE_SOURCE_DIR}/updata/crc/crc32.c
    ${CMAKE_SOURCE_DIR}/updata/crc/crc16.c
    ${CMAKE_SOURCE_DIR}/updata/image_buffer/image_buffer.c
    ${CMAKE_SOURCE_DIR}/updata/uart_rx/uart_rx.c
    ${CMAKE_SOURCE_DIR}/updata/uart_rx/uart_rx_hal.c
    ${CMAKE_SOURCE_DIR}/updata/protocol/firmware_fragment.c
    ${CMAKE_SOURCE_DIR}/updata/protocol/firmware_response.c
    ${CMAKE_SOURCE_DIR}/updata/protocol/firmware_response_hal.c
    ${CMAKE_SOURCE_DIR}/updata/protocol/firmware_package.c
    ${CMAKE_SOURCE_DIR}/updata/ota/ota_task.c
)

# 三方部分编入源码
target_sources(${CMAKE_PROJECT_NAME} PRIVATE ${FreeRTOS_Src})
target_sources(${CMAKE_PROJECT_NAME} PRIVATE ${LwIP_Src})

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
    # FreeRTOS 部分
    ${Third_Party_Dir}/FreeRTOS/portable/ARM_CM4F
    ${Third_Party_Dir}/FreeRTOS/include
    ${Third_Party_Dir}/FreeRTOS
    # LwIP 部分
    ${CMAKE_SOURCE_DIR}/LWIP/App
    ${CMAKE_SOURCE_DIR}/LWIP/Target
    ${Third_Party_Dir}/LwIP/src/include
    ${Third_Party_Dir}/LwIP/system
    ${Third_Party_Dir}/LwIP/src/include/netif/ppp
    ${Third_Party_Dir}/LwIP/src/include/lwip
    ${Third_Party_Dir}/LwIP/src/include/lwip/apps
    ${Third_Party_Dir}/LwIP/src/include/lwip/priv
    ${Third_Party_Dir}/LwIP/src/include/lwip/prot
    ${Third_Party_Dir}/LwIP/src/include/netif
    ${Third_Party_Dir}/LwIP/src/include/compat/posix
    ${Third_Party_Dir}/LwIP/src/include/compat/posix/arpa
    ${Third_Party_Dir}/LwIP/src/include/compat/posix/net
    ${Third_Party_Dir}/LwIP/src/include/compat/posix/sys
    ${Third_Party_Dir}/LwIP/src/include/compat/stdc
    ${Third_Party_Dir}/LwIP/system/arch
    # LAN8742
    ${CMAKE_SOURCE_DIR}/Drivers/BSP/Components/lan8742
    # 其他部分
    ${CMAKE_SOURCE_DIR}/bsp
    ${CMAKE_SOURCE_DIR}/app
    ${CMAKE_SOURCE_DIR}/gateway
    ${CMAKE_SOURCE_DIR}/protocol
    # updata
    ${CMAKE_SOURCE_DIR}/updata
    ${CMAKE_SOURCE_DIR}/updata/crc
    ${CMAKE_SOURCE_DIR}/updata/bsp
    ${CMAKE_SOURCE_DIR}/updata/image_buffer
    ${CMAKE_SOURCE_DIR}/updata/uart_rx
    ${CMAKE_SOURCE_DIR}/updata/protocol
    ${CMAKE_SOURCE_DIR}/updata/ota
)

# --------------------------------- User Add ---------------------------------
set(APP_SLOT "A" CACHE STRING "APP slot: A or B")
set_property(CACHE APP_SLOT PROPERTY STRINGS A B)

if(APP_SLOT STREQUAL "A")
    set(APP_BASE   0x08020000)   # 按实际的 APP1 起始地址
    set(APP_OFFSET 0x00020000)   # APP_BASE - 0x08000000
elseif(APP_SLOT STREQUAL "B")
    set(APP_BASE   0x08080000)   # 按实际的 APP2 起始地址
    set(APP_OFFSET 0x00080000)
else()
    message(FATAL_ERROR "APP_SLOT must be A or B")
endif()

set(APP_SIZE 0x60000)            # 384K，按的分区大小
# --------------------------------- User Add ---------------------------------

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
    # --------------------------------- User Add ---------------------------------
    APP_BASE_ADDR=${APP_BASE}
    APP_OFFSET=${APP_OFFSET}
    APP_SLOT_${APP_SLOT}=1       # 生成 APP_SLOT_A 或 APP_SLOT_B
    APP_SIZE_ADDR=${APP_SIZE}
    # --------------------------------- User Add ---------------------------------
)

# --------------------------------- User Add ---------------------------------
# 注意：system_stm32f4xx.c 被编译进 cmake/stm32cubemx 里的 STM32_Drivers
# OBJECT 库，不在 APP_LED_TEST 这个可执行目标里。
# 所以 USER_VECT_TAB_ADDRESS / VECT_TAB_OFFSET 必须也加给 STM32_Drivers，
# 否则 SystemInit() 里的 SCB->VTOR 重定位代码会被 #if 编译掉。
target_compile_definitions(STM32_Drivers PRIVATE
    USER_VECT_TAB_ADDRESS          # 让 SystemInit 编译 VTOR 重定位代码
    VECT_TAB_OFFSET=${APP_OFFSET}  # SystemInit 用的偏移
)
# 注意：-T 链接脚本已经由 cmake/gcc-arm-none-eabi.cmake 全局指定，
# 这里不要再加 -T，否则同一个脚本会被 ld 加载两次报
# "linker script file ... appears multiple times"。
target_link_options(${PROJECT_NAME} PRIVATE
    -Wl,--defsym=APP_BASE=${APP_BASE}
    -Wl,--defsym=APP_SIZE=${APP_SIZE}
)
# --------------------------------- User Add ---------------------------------

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # Add user defined libraries
)
