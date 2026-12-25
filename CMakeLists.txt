# Hook (Irem, 1992) recompiled - build
#
#   python tools/recompile.py            (translates your ROM set's programs to C, into src/)
#   cmake -S . -B build/msvc             (Windows, Visual Studio)
#   cmake --build build/msvc --config Release      -> build/bin/hook.exe
#
# SDL2 on Windows: the official development package SDL2-devel-2.x.x-VC.zip
# unpacked as build/downloads/sdl2 (or set SDL2_DIR). Elsewhere: the system's SDL2.
cmake_minimum_required(VERSION 3.20)
project(hook_recomp VERSION 0.7.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Release)
endif()

set(HOOK_BIN_DIR ${CMAKE_SOURCE_DIR}/build/bin CACHE PATH "Where the executables go")
foreach(config IN ITEMS "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
	set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${config} ${HOOK_BIN_DIR})
endforeach()

if(MSVC)
	# static C runtime: players need no Visual C++ redistributable
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
	add_compile_options(/W3 /utf-8 /MP)
	add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

# ---- the YM2151 core (ymfm, BSD-3-Clause, Aaron Giles) ------------------------------
add_library(ymfm STATIC third_party/ymfm/ymfm_opm.cpp)
target_include_directories(ymfm PUBLIC third_party/ymfm)

# RetroAchievements' client library (MIT), as released: the client, the server's API, the runtime and MD5 (the
# arcade's hash is the MD5 of the set's name; the rest of its hashing is not needed)
file(GLOB RCHEEVOS_SRC third_party/rcheevos/src/rapi/*.c third_party/rcheevos/src/rcheevos/*.c)
add_library(rcheevos STATIC ${RCHEEVOS_SRC} third_party/rcheevos/src/rc_client.c third_party/rcheevos/src/rc_compat.c
	third_party/rcheevos/src/rc_util.c third_party/rcheevos/src/rc_version.c third_party/rcheevos/src/rhash/md5.c)
target_include_directories(rcheevos PUBLIC third_party/rcheevos/include)
if(MSVC)
	target_compile_options(rcheevos PRIVATE /W0)
endif()

# ---- the board: CPU cores, M92 hardware, sound, ROM loading --------------------------
add_library(hook_runtime STATIC
	runtime/cpu/v33.c
	runtime/cpu/v35.c
	runtime/m92/m92.c
	runtime/m92/m92_video.c
	runtime/native/nv_video.c
	runtime/native/ns_sound.c
	runtime/native/ns_replace.c
	runtime/native/ng_wide.c
	runtime/native/ng_edges_data.c
	runtime/m92/m92_sound.c
	runtime/m92/m92_ym.cpp
	runtime/rom/romset.c
)
target_include_directories(hook_runtime PUBLIC runtime runtime/cpu runtime/m92)
target_link_libraries(hook_runtime PUBLIC ymfm)
if(NOT MSVC)
	target_compile_options(hook_runtime PRIVATE -fno-strict-aliasing)
	target_link_libraries(hook_runtime PUBLIC m)
endif()

# ---- the translated programs (tools/recompile.py writes src/) -------------------------
set(HOOK_SRC_DIR ${CMAKE_SOURCE_DIR}/src CACHE PATH "The recompiled C (tools/recompile.py)")
file(GLOB HOOK_MAIN_C CONFIGURE_DEPENDS ${HOOK_SRC_DIR}/main/*.c)
file(GLOB HOOK_SOUND_C CONFIGURE_DEPENDS ${HOOK_SRC_DIR}/sound/*.c)
if(NOT HOOK_MAIN_C OR NOT HOOK_SOUND_C)
	message(FATAL_ERROR "No recompiled program in ${HOOK_SRC_DIR}: run  python tools/recompile.py  first")
endif()
# (made before 0.7.0: the edges' limits built in, where widescreen could not move them)
file(STRINGS ${HOOK_SRC_DIR}/main/main_002.c HOOK_SOFT REGEX "NEC_PROG16" LIMIT_COUNT 1)
if(NOT HOOK_SOFT)
	message(FATAL_ERROR "The recompiled programs in ${HOOK_SRC_DIR} are from an older version: run  python tools/recompile.py  again (for each set)")
endif()
# the US and Japanese versions (python tools/recompile.py --rom hooku.zip / hookj.zip): optional;
# without them those versions run in the interpreter
set(HOOK_PROGRAM_C ${HOOK_MAIN_C} ${HOOK_SOUND_C} runtime/m92/m92_programs.c)
set(HOOK_PROGRAM_DEFS "")
foreach(v mainu mainj soundj)
	file(GLOB c CONFIGURE_DEPENDS ${HOOK_SRC_DIR}/${v}/*.c)
	if(c)
		list(APPEND HOOK_PROGRAM_C ${c})
		string(TOUPPER ${v} V)
		list(APPEND HOOK_PROGRAM_DEFS HOOK_HAVE_${V})
	endif()
endforeach()
message(STATUS "Translated programs: main sound ${HOOK_PROGRAM_DEFS}")
add_library(hook_program STATIC ${HOOK_PROGRAM_C})
target_compile_definitions(hook_program PRIVATE ${HOOK_PROGRAM_DEFS})
target_link_libraries(hook_program PUBLIC hook_runtime)
if(MSVC)
	target_compile_options(hook_program PRIVATE /bigobj /wd4102 /wd4244 /wd4146 /wd4018 /wd4554 /wd4189 /wd4101)
else()
	target_compile_options(hook_program PRIVATE -fno-strict-aliasing -Wno-unused-label -Wno-unused-variable)
endif()

# ---- the game in a window (SDL2) -----------------------------------------------------
if(WIN32 AND NOT SDL2_DIR AND EXISTS ${CMAKE_SOURCE_DIR}/build/downloads/sdl2/cmake)
	set(SDL2_DIR ${CMAKE_SOURCE_DIR}/build/downloads/sdl2/cmake)
endif()
find_package(SDL2 REQUIRED)

add_executable(hook WIN32
	ports/sdl2/main.c
	ports/sdl2/config.c
	ports/sdl2/input.c
	ports/sdl2/audio.c
	ports/sdl2/states.c
	ports/sdl2/overlay.c
	ports/sdl2/coverage.c
	ports/sdl2/crash.c
	ports/sdl2/hiscore.c
	ports/sdl2/replay.c
	ports/sdl2/replay_bar.c
	ports/sdl2/mame_export.c
	ports/sdl2/launcher.c
	ports/sdl2/game.c
	ports/sdl2/plus.c
	ports/sdl2/plus_art.c
	ports/sdl2/plus_random.c
	ports/sdl2/practice.c
	ports/sdl2/practice_art.c
	ports/sdl2/foe_bar.c
	ports/sdl2/ex_fx.c
	ports/sdl2/colors.c
	ports/sdl2/color_parts.c
	ports/sdl2/hires.c
	ports/sdl2/demo.c
	ports/sdl2/theme.c
	ports/sdl2/game_sounds.c
	ports/sdl2/art.c
	ports/sdl2/ui/gfx.c
	ports/sdl2/ui/retro.c
	ports/sdl2/ui/scene.c
	ports/sdl2/ui/widgets.c
	ports/sdl2/ui/music.c
	ports/sdl2/ui/intro.c
	ports/sdl2/ra.c
)
set(HOOK_UI_INCLUDES ports/sdl2 ports/sdl2/ui third_party/stb)
target_include_directories(hook PRIVATE ${HOOK_UI_INCLUDES})
target_link_libraries(hook PRIVATE hook_net hook_program hook_runtime rcheevos)
if(TARGET SDL2::SDL2main)
	target_link_libraries(hook PRIVATE SDL2::SDL2main)
endif()
target_link_libraries(hook PRIVATE SDL2::SDL2)
if(WIN32)
	target_link_libraries(hook PRIVATE dbghelp comdlg32 winhttp)
	# a console build for tests and logs: hook_console.exe
	add_executable(hook_console $<TARGET_PROPERTY:hook,SOURCES>)
	target_include_directories(hook_console PRIVATE ${HOOK_UI_INCLUDES})
	target_link_libraries(hook_console PRIVATE hook_net hook_program hook_runtime rcheevos SDL2::SDL2 dbghelp comdlg32 winhttp)
	if(TARGET SDL2::SDL2main)
		target_link_libraries(hook_console PRIVATE SDL2::SDL2main)
	endif()
	# full debug info for the frontend and the board (not the translated program), so crash logs name
	# the function and line; the .pdb files stay in build/ and are not shipped
	if(MSVC)
		foreach(t hook hook_console hook_runtime)
			target_compile_options(${t} PRIVATE $<$<CONFIG:Release>:/Zi>)
		endforeach()
		foreach(t hook hook_console)
			target_link_options(${t} PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
		endforeach()
	endif()
	# SDL2.dll beside the program
	add_custom_command(TARGET hook POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:hook>)
endif()
# the menu's fonts (and any title.png / music.ogg of your own) beside the program
add_custom_command(TARGET hook POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:hook>/assets)

# ---- tests ----------------------------------------------------------------------------
add_executable(cpu_diff tests/cpu_diff.c)
target_link_libraries(cpu_diff PRIVATE hook_program hook_runtime)

# ctest: the differential test needs the ROM set (-DHOOK_ROM=path/to/hook.zip)
set(HOOK_ROM "" CACHE FILEPATH "The hook.zip ROM set, for the tests")
if(HOOK_ROM)
	enable_testing()
	add_test(NAME cpu_diff COMMAND cpu_diff ${HOOK_ROM} 2)
	add_test(NAME boot_headless COMMAND hook_console --rom ${HOOK_ROM} --headless --frames 600)
	# the native renderer against the board's, every frame (attract mode); and with frames cut into many bands
	add_test(NAME renderer_parity COMMAND hook_console --rom ${HOOK_ROM} --headless --frames 6000 --renderer compare)
	add_test(NAME renderer_parity_bands COMMAND hook_console --rom ${HOOK_ROM} --headless --frames 3000 --renderer compare --render-split 13)
	add_test(NAME hires_filters COMMAND hook_console --rom ${HOOK_ROM} --headless --frames 600 --renderer compare --filter soft 3)
	# the native sound driver beside the sound board, its RAM and chip writes checked after each frame
	add_test(NAME sound_parity COMMAND hook_console --rom ${HOOK_ROM} --headless --frames 12000 --sound compare)
	add_test(NAME rollback_selftest COMMAND net_test ${HOOK_ROM} selftest 3000)
	# the same with the native sound driver (its state, saved and loaded back, must play the same)
	add_test(NAME rollback_selftest_native COMMAND net_test ${HOOK_ROM} selftest 3000)
	add_test(NAME netplay_4p_native COMMAND net_test ${HOOK_ROM} 4 900 120 8)
	add_test(NAME netplay_stage_native COMMAND net_test ${HOOK_ROM} stages 2 1 60 5)
	set_tests_properties(rollback_selftest_native netplay_4p_native netplay_stage_native PROPERTIES ENVIRONMENT HOOK_SOUND_DRIVER=native)
	# widescreen's rule (the arrivals moved out): online, every peer plays the host's
	add_test(NAME netplay_stage_wide COMMAND net_test ${HOOK_ROM} stages 2 1 60 5)
	set_tests_properties(netplay_stage_wide PROPERTIES ENVIRONMENT HOOK_WIDE=53)
	# no slowdown's rule (the main CPU 8 times as fast): online, every peer plays the host's
	add_test(NAME netplay_stage_fast COMMAND net_test ${HOOK_ROM} stages 2 1 60 5)
	set_tests_properties(netplay_stage_fast PROPERTIES ENVIRONMENT HOOK_NO_SLOWDOWN=1)
	add_test(NAME netplay_2p COMMAND net_test ${HOOK_ROM} 2 900 60 5)
	add_test(NAME netplay_4p COMMAND net_test ${HOOK_ROM} 4 900 120 8)
	add_test(NAME netplay_punch COMMAND net_test ${HOOK_ROM} punch 600 30 0)
	add_test(NAME netplay_punch_4p COMMAND net_test ${HOOK_ROM} punch4 600 60 2)
	add_test(NAME netplay_plus COMMAND net_test ${HOOK_ROM} 2 3000 100 5 plus 3)
	add_test(NAME board_reset COMMAND net_test ${HOOK_ROM} resettest 3000)
	add_test(NAME netplay_drops COMMAND net_test ${HOOK_ROM} drops)
	add_test(NAME netplay_two_stages COMMAND net_test ${HOOK_ROM} stages 2 2 60 5)
	add_test(NAME netplay_4p_stage COMMAND net_test ${HOOK_ROM} stages 4 1 120 8)
	add_test(NAME netplay_3p COMMAND net_test ${HOOK_ROM} 3 900 90 6)
	add_test(NAME netplay_3p_stage COMMAND net_test ${HOOK_ROM} stages 3 1 90 6)

	# The whole game, its ending and the loop back to stage 1, online with 2, 3 and 4 players, for each
	# version found. About 14 minutes for all nine with -j9; label "long" (skip them with: ctest -LE long).
	# The US and Japanese sets default to hooku.zip / hookj.zip beside HOOK_ROM.
	get_filename_component(_hook_rom_dir ${HOOK_ROM} DIRECTORY)
	set(HOOK_ROM_US "" CACHE FILEPATH "The hooku.zip ROM set (US), for the tests")
	set(HOOK_ROM_JP "" CACHE FILEPATH "The hookj.zip ROM set (Japan), for the tests")
	set(_rom_world ${HOOK_ROM})
	set(_rom_us ${HOOK_ROM_US})
	set(_rom_jp ${HOOK_ROM_JP})
	if(NOT _rom_us AND EXISTS ${_hook_rom_dir}/hooku.zip)
		set(_rom_us ${_hook_rom_dir}/hooku.zip)
	endif()
	if(NOT _rom_jp AND EXISTS ${_hook_rom_dir}/hookj.zip)
		set(_rom_jp ${_hook_rom_dir}/hookj.zip)
	endif()
	foreach(_ver world us jp)
		if(_rom_${_ver})
			if(NOT _ver STREQUAL "world")
				add_test(NAME boot_headless_${_ver} COMMAND hook_console --rom ${_rom_${_ver}} --headless --frames 600)
			endif()
			foreach(_p 2 3 4)
				add_test(NAME loop_${_ver}_${_p}p COMMAND net_test ${_rom_${_ver}} stages ${_p} 7 60 5)
				set_tests_properties(loop_${_ver}_${_p}p PROPERTIES LABELS long TIMEOUT 1800)
			endforeach()
		else()
			message(STATUS "No ${_ver} ROM set found: its loop tests are left out")
		endif()
	endforeach()
endif()

# ---- netplay ---------------------------------------------------------------------------
add_library(hook_net STATIC
	ports/sdl2/net/sock.c
	ports/sdl2/net/nat.c
	ports/sdl2/net/gamecode.c
	ports/sdl2/net/netplay.c
)
target_include_directories(hook_net PUBLIC ports/sdl2/net)
if(MSVC)
	target_compile_options(hook_net PRIVATE $<$<CONFIG:Release>:/Zi>)
endif()
target_link_libraries(hook_net PUBLIC hook_runtime)
if(WIN32)
	target_link_libraries(hook_net PUBLIC ws2_32 iphlpapi)
endif()
add_executable(net_test tests/net_test.c ports/sdl2/plus.c ports/sdl2/plus_art.c ports/sdl2/color_parts.c ports/sdl2/plus_random.c ports/sdl2/game.c)
target_link_libraries(net_test PRIVATE hook_net hook_program hook_runtime)
