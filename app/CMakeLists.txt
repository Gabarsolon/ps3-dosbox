cmake_minimum_required(VERSION 3.20)
project(ps3-dosbox C CXX ASM)

# Test build for RPCS3: runs the program named in autotest.txt
option(AUTOTEST "Emulator test build" OFF)

# Test build for a console: writes how long each block of generated code takes
option(BLOCKTIME "Block time test build" OFF)

include(ps3-self)

get_filename_component(CORE "${CMAKE_CURRENT_SOURCE_DIR}/../core" ABSOLUTE)
set(COMMON "${CORE}/libretro/deps/common")

# the source list of the core
file(READ "${CORE}/libretro/Makefile.common" LIST)
string(REGEX MATCHALL "(CORE_DIR|LIBRETRO_COMM_DIR)\\)/[a-z0-9_/]+\\.(cpp|c)" LIST "${LIST}")
set(CORE_SOURCES)
foreach(ITEM IN LISTS LIST)
	if(ITEM MATCHES "ipx|win32|libco")
		continue()
	elseif(ITEM MATCHES "^CORE_DIR\\)/(.*)")
		list(APPEND CORE_SOURCES "${CORE}/${CMAKE_MATCH_1}")
	elseif(ITEM MATCHES "^LIBRETRO_COMM_DIR\\)/(.*)")
		list(APPEND CORE_SOURCES "${COMMON}/${CMAKE_MATCH_1}")
	endif()
endforeach()

add_library(dosbox-core OBJECT ${CORE_SOURCES} "${CORE}/libretro/co_ppc64be.c" "${CORE}/libretro/ps3_libc.c")
target_include_directories(dosbox-core PRIVATE "${CORE}/src" "${CORE}/libretro" "${COMMON}/include" "${CORE}/include"
	"${CORE}/src/midi/munt" "${CORE}/libretro/fakesdl/SDL")
target_compile_definitions(dosbox-core PRIVATE __LIBRETRO__ WITH_FAKE_SDL WORDS_BIGENDIAN=1 MSB_FIRST HAVE_STDINT_H
	__PSL1GHT__ __PS3__)
if(BLOCKTIME)
	target_compile_definitions(dosbox-core PRIVATE DRC_BLOCK_LOG DRC_BLOCK_TIME)
endif()
target_compile_options(dosbox-core PRIVATE -O2 -w -mcpu=cell -mno-altivec
	"SHELL:-include retro_endianness.h" "SHELL:-include dynarec.h" "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ps3_compat.h>")

add_executable(ps3-dosbox
	source/main.cpp source/video.cpp source/audio.cpp source/input.cpp source/picker.cpp source/settings.cpp
	source/log.cpp source/jit_probe.cpp $<TARGET_OBJECTS:dosbox-core>)
set_target_properties(ps3-dosbox PROPERTIES CXX_STANDARD 17 C_STANDARD 11)
target_include_directories(ps3-dosbox PRIVATE "${COMMON}/include")
target_compile_options(ps3-dosbox PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-O2 -Wall -Wextra>)
if(AUTOTEST)
	target_compile_definitions(ps3-dosbox PRIVATE AUTOTEST)
endif()
if(BLOCKTIME)
	target_compile_definitions(ps3-dosbox PRIVATE BLOCKTIME)
endif()
ps3_add_spu_image(ps3-dosbox NAME ps3dosbox_draw SOURCES spu/draw.c LIBS sputhread)
target_link_options(ps3-dosbox PRIVATE "SHELL:-T ${CMAKE_CURRENT_SOURCE_DIR}/codecache.ld" "SHELL:-T lv2.ld"
	"LINKER:--wrap=time,--wrap=gettimeofday,--wrap=ftime" "LINKER:-Map=${CMAKE_CURRENT_BINARY_DIR}/ps3-dosbox.map")
target_link_libraries(ps3-dosbox PRIVATE rsx gcm_cmd gcm_sys audio io sysutil_np_stub sysutil sysmodule sysfs rt lv2 m)

ps3_add_self(ps3-dosbox OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/out")
