cmake_minimum_required(VERSION 3.24)
# The one place the version is written: About, VERSIONINFO, the installer and the
# release file names all read it from here.
project(C64Emu VERSION 0.4.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Visual Studio solutions (tools/make-vs2022.ps1): wx's projects go in solution folders.
set_property(GLOBAL PROPERTY USE_FOLDERS ON)
# Static CRT on MSVC: the exe needs no redistributables. Set before any target.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(CTest)
find_package(Threads REQUIRED)
if(MSVC)
  add_compile_options(/utf-8 /EHsc)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()

# ---------------------------------------------------------------------------
# Emulator core, host audio and the application layer (no GUI toolkit)
# ---------------------------------------------------------------------------
set(RESID resid16/envelope.cc resid16/extfilt.cc resid16/filter.cc resid16/sid.cc resid16/voice.cc resid16/wave.cc)
add_library(c64_core cpu_6502.cpp commodore64.cpp commodore1541.cpp c1541_lle.cpp gcr_disk.cpp via6522.cpp cia_6526.cpp VICII.cpp sid_6581.cpp ${RESID} sys_log.cpp)
target_include_directories(c64_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(c64_core PUBLIC Threads::Threads)
# Game controllers (host/input/padin.h): XInput on Windows, evdev on Linux. The mapping from a
# pad's state to the C64 joystick is plain code, the same on both.
target_sources(c64_core PRIVATE host/input/pad_to_joystick.cpp)
if(WIN32)
  target_sources(c64_core PRIVATE host/input/padin_xinput.cpp)
  target_link_libraries(c64_core PUBLIC xinput)
else()
  target_sources(c64_core PRIVATE host/input/linux/padin_evdev.cpp host/input/linux/evdev_device.cpp host/input/linux/evdev_joystick.cpp host/input/pad_map.cpp)
  target_include_directories(c64_core PRIVATE host/input)
endif()
add_library(c64_audio host/audio/mixer.cpp host/audio/voice_mixer.cpp host/audio/wav_writer.cpp)
target_include_directories(c64_audio PUBLIC host/audio PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# The audio code logs through sys_log, which lives in c64_core.
target_link_libraries(c64_audio PUBLIC c64_core Threads::Threads)
if(WIN32)
  target_sources(c64_audio PRIVATE host/audio/xaudio2_backend.cpp host/audio/audio_3d.cpp)
  target_link_libraries(c64_audio PUBLIC xaudio2 ole32)
else()
  find_package(ALSA REQUIRED)
  target_sources(c64_audio PRIVATE host/audio/linux/alsa_backend.cpp host/audio/linux/audio_3d_null.cpp)
  target_link_libraries(c64_audio PUBLIC ALSA::ALSA)
endif()
add_library(c64_host c64_emu.cpp c64_keymap.cpp iniFile.cpp frontend/worker.cpp frontend/file_kind.cpp)
target_link_libraries(c64_host PUBLIC c64_core c64_audio)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(BUILD_TESTING)
  file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
  add_executable(test_worker tests/test_worker.cpp)
  target_link_libraries(test_worker PRIVATE c64_host)
  add_executable(test_file_kind tests/test_file_kind.cpp)
  target_link_libraries(test_file_kind PRIVATE c64_host)
  target_include_directories(test_file_kind PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME file_kind COMMAND test_file_kind WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  add_executable(test_keymap tests/test_keymap.cpp)
  target_link_libraries(test_keymap PRIVATE c64_host)
  target_include_directories(test_keymap PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME keymap COMMAND test_keymap WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  add_executable(test_disk_load tests/test_disk_load.cpp)
  target_link_libraries(test_disk_load PRIVATE c64_core)
  add_executable(diag_save tests/diag_save.cpp)
  target_link_libraries(diag_save PRIVATE c64_core)
  # A test that cannot run (its input file is not available) exits with 77,
  # which CTest reports as skipped instead of passed. Tests write their
  # scratch files to tests/ under the working directory.
  # The TAP reader is checked without ROMs; with C64_TEST_ROM_DIR the KERNAL
  # also loads a generated tape through the datasette, in PAL and NTSC.
  add_executable(test_tape_load tests/test_tape_load.cpp)
  target_link_libraries(test_tape_load PRIVATE c64_core)
  add_test(NAME tape_load COMMAND test_tape_load "${C64_TEST_ROM_DIR}")
  foreach(name via6522 via6522_full cycle_accuracy cia cia_serial vicii gcr d64err cart compatibility disk_surface disk_bits klaus c1541_boot)
    add_executable(test_${name} tests/test_${name}.cpp)
    target_link_libraries(test_${name} PRIVATE c64_core)
    add_test(NAME ${name} COMMAND test_${name} WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77)
  endforeach()
  add_executable(test_pad_to_joystick tests/test_pad_to_joystick.cpp host/input/pad_to_joystick.cpp)
  target_include_directories(test_pad_to_joystick PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pad_to_joystick COMMAND test_pad_to_joystick WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  add_executable(test_host_settings tests/test_host_settings.cpp iniFile.cpp)
  target_include_directories(test_host_settings PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME host_settings COMMAND test_host_settings WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  # Tests that boot the real machine need the C64 ROMs, which are not part of
  # the repository: -DC64_TEST_ROM_DIR=<folder with the ROM files> runs them.
  set(C64_TEST_ROM_DIR "" CACHE PATH "Folder with the C64 and 1541 ROMs, for the tests that boot the machine")
  if(C64_TEST_ROM_DIR)
    add_test(NAME worker COMMAND test_worker "${C64_TEST_ROM_DIR}" "${CMAKE_BINARY_DIR}/tests/worker")
    add_test(NAME disk_load COMMAND test_disk_load "${C64_TEST_ROM_DIR}" "${CMAKE_BINARY_DIR}/tests/disk_load")
    set_tests_properties(c1541_boot PROPERTIES ENVIRONMENT "DOS1541_ROM=${C64_TEST_ROM_DIR}/dos1541")
  else()
    message(STATUS "C64_TEST_ROM_DIR is not set: the worker, disk_load and c1541_boot tests will not run")
  endif()
  if(WIN32)
    add_executable(test_monitor_select tests/test_monitor_select.cpp host/window/monitor_select.cpp)
    target_include_directories(test_monitor_select PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_monitor_select PRIVATE user32)
    add_test(NAME monitor_select COMMAND test_monitor_select)
  endif()
endif()

# ---------------------------------------------------------------------------
# The wxWidgets program (house setup, as FreeSnip and Skein Downloader)
# ---------------------------------------------------------------------------
option(C64_BUILD_GUI "Build the wxWidgets program (off: core libraries and tests only)" ON)
if(NOT C64_BUILD_GUI)
  return()
endif()
# wxWidgets, static: wxMSW on Windows (static CRT, no DLLs), wxGTK 3 on Linux.
set(wxBUILD_SHARED OFF CACHE BOOL "" FORCE)
set(wxBUILD_USE_STATIC_RUNTIME ON CACHE BOOL "" FORCE)
set(wxBUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(wxBUILD_TESTS OFF CACHE BOOL "" FORCE)
set(wxBUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(wxBUILD_LOCALES OFF CACHE BOOL "" FORCE)
set(wxBUILD_INSTALL OFF CACHE BOOL "" FORCE)
# No image libraries or zlib in wx: the icon, the Ko-fi cup and screenshots go through the
# shared png_loader and zip_reader (host/image, frontend/image.cpp).
foreach(feature LIBJPEG LIBPNG ZLIB LIBTIFF LIBWEBP NANOSVG EXPAT REGEX)
  set(wxUSE_${feature} OFF CACHE STRING "" FORCE)
endforeach()
# DETECT_SM, UIACTIONSIMULATOR and XTEST would link libSM, libICE and libXtst, which a
# Wayland-only system may lack. JOYSTICK: controllers go through XInput and evdev.
foreach(feature WEBVIEW WEBVIEW_EDGE WEBVIEW_IE WEBREQUEST MEDIACTRL HTML XML XRC RICHTEXT STC AUI RIBBON PROPGRID SVG ARCHIVE_STREAMS ZIPSTREAM TARSTREAM JOYSTICK SOCKETS PROTOCOL URL PROTOCOL_FTP PROTOCOL_HTTP PROTOCOL_FILE FS_INET FS_ARCHIVE FS_ZIP SECRETSTORE LIBLZMA GIF PCX TGA IFF PNM ARTPROVIDER_TANGO IPC HELP WXHTML_HELP MS_HTML_HELP DETECT_SM UIACTIONSIMULATOR XTEST APPINDICATOR)
  set(wxUSE_${feature} OFF CACHE BOOL "" FORCE)
endforeach()
if(NOT WIN32)
  set(wxBUILD_TOOLKIT gtk3 CACHE STRING "" FORCE)
  # The picture is drawn with OpenGL; on Wayland that needs the EGL canvas.
  set(wxUSE_GLCANVAS_EGL ON CACHE BOOL "" FORCE)
  set(wxUSE_WAYLAND ON CACHE BOOL "" FORCE)
endif()
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/wxWidgets/CMakeLists.txt")
  message(FATAL_ERROR "wxWidgets is missing from vendor/wxWidgets. It is a git submodule: run\n"
    "  git submodule update --init --recursive\nor clone with --recursive.")
endif()
# The C64 picture is an OpenGL texture drawn through a shader (frontend/gl_view.cpp).
set(wxUSE_OPENGL ON CACHE BOOL "" FORCE)
set(wxUSE_GLCANVAS ON CACHE BOOL "" FORCE)
add_subdirectory(vendor/wxWidgets EXCLUDE_FROM_ALL)

# The OpenGL 3.3 functions come from host/gl/aae_gl.c, made by the shared glgen
# (tools/glgen/glgen.json) with only the names frontend/ uses. AAEGL_NO_GLU: no GLU
# function is used, and the Freedesktop runtime the Flatpak builds against ships no GL/glu.h.
find_package(OpenGL REQUIRED)
add_library(c64_gl STATIC host/gl/aae_gl.c)
target_compile_definitions(c64_gl PUBLIC AAEGL_NO_GLU)
target_include_directories(c64_gl PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(c64_gl PUBLIC OpenGL::GL ${CMAKE_DL_LIBS})
if(NOT WIN32)
  target_link_libraries(c64_gl PUBLIC OpenGL::EGL)
endif()

# PNG decoding and encoding (shared png_loader, which uses zip_reader's DEFLATE and CRC-32).
add_library(c64_png STATIC host/image/png_loader.cpp host/image/zip_reader.cpp)
target_include_directories(c64_png PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

set(sources
    frontend/app.cpp frontend/launch_options.cpp frontend/key_input.cpp
    frontend/main_frame.cpp frontend/main_frame_menu.cpp frontend/main_frame_paint.cpp
    frontend/main_frame_input.cpp frontend/main_frame_dialogs.cpp frontend/main_frame_test.cpp
    frontend/about.cpp frontend/image.cpp frontend/gl_view.cpp frontend/tv_dialog.cpp
    frontend/tv_presets.cpp frontend/keyboard_dialog.cpp frontend/drive_light.cpp)
# PNGs compiled in as byte arrays: the app icon at 256 px (made by tools/make-icons.py),
# which appIconImage scales for the window and About box, and the Ko-fi cup logo for the
# Ko-fi button (the rest of the button is drawn).
function(embed_png png header name)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${png}")
  file(READ "${png}" hex HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
  file(RELATIVE_PATH source "${CMAKE_CURRENT_SOURCE_DIR}" "${png}")
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/${header}"
    CONTENT "// Generated from ${source} by CMakeLists.txt.\nstatic const unsigned char ${name}[] = {${hex}};\n")
endfunction()
embed_png("${CMAKE_CURRENT_SOURCE_DIR}/packaging/icons/hicolor/256x256/apps/io.github.tcottrill.C64Emu.png" app_icon.h appIconPng)
embed_png("${CMAKE_CURRENT_SOURCE_DIR}/frontend/res/kofi-cup.png" kofi_cup.h kofiCup)
if(WIN32)
  set(rc_version "${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0")
  # Explorer shows the exe's first icon group; the window loads the same one
  # (appIcons in frontend/image.cpp). tools/make-icons.py builds packaging/icons.
  set(C64EMU_ICONS "${CMAKE_CURRENT_SOURCE_DIR}/packaging/icons")
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/c64emu.rc" CONTENT
"appicon ICON \"${C64EMU_ICONS}/c64emu.ico\"
1 VERSIONINFO
FILEVERSION ${rc_version}
PRODUCTVERSION ${rc_version}
BEGIN
  BLOCK \"StringFileInfo\"
  BEGIN
    BLOCK \"040904B0\"
    BEGIN
      VALUE \"CompanyName\", \"Tim Cottrill\"
      VALUE \"FileDescription\", \"C64Emu\"
      VALUE \"LegalCopyright\", \"Copyright (C) 2026 Tim Cottrill\"
      VALUE \"FileVersion\", \"${PROJECT_VERSION}\"
      VALUE \"InternalName\", \"c64emu\"
      VALUE \"OriginalFilename\", \"c64emu.exe\"
      VALUE \"ProductName\", \"C64Emu\"
      VALUE \"ProductVersion\", \"${PROJECT_VERSION}\"
    END
  END
  BLOCK \"VarFileInfo\"
  BEGIN
    VALUE \"Translation\", 0x409, 1200
  END
END
")
  add_executable(c64emu WIN32 ${sources} host/window/monitor_select.cpp "${CMAKE_CURRENT_BINARY_DIR}/c64emu.rc")
  target_link_libraries(c64emu PRIVATE c64_host c64_gl c64_png wx::gl wx::core wx::base user32 winmm)
  # Per-Monitor V2 DPI awareness and common controls v6.
  target_link_options(c64emu PRIVATE /MANIFEST:EMBED "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/app.manifest")
  set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT c64emu)
  set_target_properties(c64emu PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
  add_executable(c64emu ${sources})
  target_link_libraries(c64emu PRIVATE c64_host c64_gl c64_png wx::gl wx::core wx::base PkgConfig::GTK3)
  install(TARGETS c64emu RUNTIME DESTINATION bin)
  install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/packaging/icons/hicolor" DESTINATION share/icons)
endif()
target_compile_definitions(c64emu PRIVATE C64EMU_VERSION="${PROJECT_VERSION}")
target_include_directories(c64emu PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
# Packaging builds with a read-only source tree set their own folder.
set(C64EMU_OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/dist" CACHE PATH "Folder for the built executable")
set_target_properties(c64emu PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${C64EMU_OUTPUT_DIR}$<$<CONFIG:Debug>:/debug>")
if(BUILD_TESTING)
  # Opens the real window with a synthetic picture (no ROMs, no audio) and exits.
  # Needs a display (on Linux, run the tests from a desktop or WSLg session).
  add_test(NAME smoke_test COMMAND c64emu --smoke-test)
  # The TV preset files: file names, save and load, forgiving parsing. No window and no GL
  # context; it links the GL loader only because GlView's knob table lives in gl_view.cpp.
  add_executable(test_tv_presets tests/test_tv_presets.cpp frontend/tv_presets.cpp frontend/gl_view.cpp)
  target_include_directories(test_tv_presets PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/frontend)
  target_link_libraries(test_tv_presets PRIVATE c64_host c64_gl wx::base)
  add_test(NAME tv_presets COMMAND test_tv_presets WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
