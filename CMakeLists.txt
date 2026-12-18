cmake_minimum_required(VERSION 3.21)
project(MinecraftPE_PS2 C CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT DEFINED PS2DEV)
    if(DEFINED ENV{PS2DEV})
        set(PS2DEV "$ENV{PS2DEV}")
    else()
        set(PS2DEV "C:/Users/user/OptiCraftHeritageEdition-PR4/psdevwindows")
    endif()
endif()
if(NOT DEFINED PS2SDK)
    if(DEFINED ENV{PS2SDK})
        set(PS2SDK "$ENV{PS2SDK}")
    else()
        set(PS2SDK "${PS2DEV}/ps2sdk")
    endif()
endif()

file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

add_definitions(
    -DPLATFORM_PS2=1
    -D__PS2__=1
    -DMCPSP=1
    -DMCPSP_DIAG=0
)

option(MCPE_NET_SELFTEST "Run the network/RakNet self-test at boot and exit" OFF)
set(MCPE_NET_SELFTEST_HOST "127.0.0.1" CACHE STRING "Host used by MCPE_NET_SELFTEST")
set(MCPE_NET_SELFTEST_PORT "19132" CACHE STRING "UDP port used by MCPE_NET_SELFTEST")
if(MCPE_NET_SELFTEST)
    add_definitions(
        -DMCPE_NET_SELFTEST=1
        "-DMCPE_NET_SELFTEST_HOST=\"${MCPE_NET_SELFTEST_HOST}\""
        -DMCPE_NET_SELFTEST_PORT=${MCPE_NET_SELFTEST_PORT}
    )
endif()

include_directories(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/compat"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${PS2SDK}/ee/include"
    "${PS2SDK}/common/include"
    "${PS2SDK}/ports/include"
    "${PS2DEV}/gsKit/include"
)

link_directories(
    "${PS2SDK}/ee/lib"
    "${PS2SDK}/ports/lib"
    "${PS2DEV}/gsKit/lib"
)

set(VU1_TERRAIN_VSM "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/render_ps2/mcpe_vu1_terrain.vsm")
set(VU1_TERRAIN_OBJ "${CMAKE_CURRENT_BINARY_DIR}/mcpe_vu1_terrain.o")
add_custom_command(
    OUTPUT "${VU1_TERRAIN_OBJ}"
    COMMAND "${PS2DEV}/dvp/bin/dvp-as" "${VU1_TERRAIN_VSM}" -o "${VU1_TERRAIN_OBJ}"
    DEPENDS "${VU1_TERRAIN_VSM}"
    COMMENT "Assembling VU1 terrain microprogram"
)

add_executable(mcpe.elf
    ${GAME_SOURCES}
    "${VU1_TERRAIN_OBJ}"
)

set_target_properties(mcpe.elf PROPERTIES
    OUTPUT_NAME "mcpe.elf"
    COMPILE_FLAGS "-O2 -G0 -Wall -Wno-unused-function -Wno-unused-variable -Wno-sign-compare -fno-exceptions -fno-rtti"
)

target_link_options(mcpe.elf PRIVATE
    "-T${CMAKE_CURRENT_SOURCE_DIR}/cmake/linkfile.ld"
    "-Wl,-zmax-page-size=128"
    "-Wl,--undefined=errno"
)

target_link_libraries(mcpe.elf
    gskit
    dmakit
    dma
    graph
    png
    z
    m
    pad
    mc
    vux
    ps2ip
    netman
    patches
    kernel
    c
)

set(BIN_OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bin/ps2")
set_target_properties(mcpe.elf PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${BIN_OUTPUT_DIR}"
)

find_package(Python3 COMPONENTS Interpreter)
if(NOT Python3_Interpreter_FOUND)
    find_program(PYTHON3_FALLBACK NAMES python3 python)
    if(PYTHON3_FALLBACK)
        set(Python3_EXECUTABLE "${PYTHON3_FALLBACK}")
    endif()
endif()
if(NOT Python3_EXECUTABLE)
    message(FATAL_ERROR "Python 3 is required to pack data/ into assets.pak")
endif()

file(GLOB_RECURSE GAME_DATA_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/data/*"
)

add_custom_command(
    OUTPUT "${BIN_OUTPUT_DIR}/assets.pak"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${BIN_OUTPUT_DIR}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/make_pak.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/data"
            "${BIN_OUTPUT_DIR}/assets.pak"
    DEPENDS ${GAME_DATA_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/scripts/make_pak.py"
    COMMENT "Packing game data assets into assets.pak"
    VERBATIM
)
add_custom_target(assets_pak ALL DEPENDS "${BIN_OUTPUT_DIR}/assets.pak")
add_dependencies(mcpe.elf assets_pak)
