# Define the list of source files
set(SOURCE_FILES
        src/a2065.cpp
        src/a2091.cpp
        src/a4092.cpp
        src/akiko.cpp
        src/amax.cpp
        src/ar.cpp
        src/arcadia.cpp
		src/atonce.cpp
        src/audio.cpp
        src/autoconf.cpp
        src/blitfunc.cpp
        src/blittable.cpp
        src/blitter.cpp
        src/blkdev.cpp
        src/blkdev_cdimage.cpp
        src/bsdsocket.cpp
        src/calc.cpp
        src/catweasel.cpp
        src/cd32_fmv.cpp
        src/cd32_fmv_genlock.cpp
        src/cdrom.cpp
        src/cdtv.cpp
        src/cdtvcr.cpp
        src/cfgfile.cpp
        src/cia.cpp
        src/consolehook.cpp
        src/cpuboard.cpp
        src/cpu_thread.cpp
        src/crc32.cpp
        src/custom.cpp
        src/debug.cpp
        src/debugmem.cpp
        src/def_icons.cpp
        src/devices.cpp
        src/disasm.cpp
        src/disk.cpp
        src/diskutil.cpp
        src/dlopen.cpp
        src/dongle.cpp
        src/draco.cpp
        src/drawing.cpp
        src/driveclick.cpp
        src/enforcer.cpp
        src/ethernet.cpp
        src/events.cpp
        src/expansion.cpp
        src/fdi2raw.cpp
        src/filesys.cpp
        src/flashrom.cpp
        src/fpp.cpp
        src/fpp_native.cpp
        src/fpp_softfloat.cpp
        src/softfloat/softfloat.cpp
        src/softfloat/softfloat_decimal.cpp
        src/softfloat/softfloat_fpsp.cpp
        src/softfloat/softfloat_dd.cpp
        src/framebufferboards.cpp
        src/zz9000.cpp
        src/zz9000_sdk.cpp
        src/zz9000_sdk_audio_codec.cpp
        src/zz9000_sdk_codec_ring.cpp
        src/zz9000_sdk_webp.cpp
        src/zz9000_sdk_media_av.cpp
        src/zz9000_sdk_console.cpp
        src/zz9000_sdk_decompress.cpp
        src/zz9000_sdk_media_output.cpp
        src/zz9000_sdk_subpicture.cpp
        src/zz9000_sdk_subpicture_kernels.cpp
        src/zz9000_sdk_ts.cpp
        src/zz9000_sdk_pcm.cpp
        src/zz9000_sdk_voice.cpp
        src/zz9000_sdk_voice_kernels.cpp
        src/fsdb.cpp
        src/fsusage.cpp
        src/gayle.cpp
        src/gdb_monitor.cpp
        src/gdb_protocol.cpp
        src/gdb_server.cpp
        src/gdb_target.cpp
        src/gfxboard.cpp
        src/gfxlib.cpp
        src/gfxutil.cpp
        src/hardfile.cpp
        src/hrtmon.rom.cpp
        src/ide.cpp
        src/idecontrollers.cpp
        src/identify.cpp
        src/ini.cpp
        src/inputdevice.cpp
        src/inputrecord.cpp
        src/isofs.cpp
        src/keybuf.cpp
        src/keymap_typing.cpp
        src/luascript.cpp
        src/main.cpp
        src/memory.cpp
        src/mos6502.cpp
        src/midiemu.cpp
        src/native2amiga.cpp
        src/ncr9x_scsi.cpp
        src/ncr_scsi.cpp
        src/parser.cpp
        src/pci.cpp
        src/rommgr.cpp
        src/rtc.cpp
        src/sampler.cpp
        src/sana2.cpp
        src/savestate.cpp
        src/scp.cpp
        src/scsi.cpp
        src/scsiemul.cpp
        src/scsinet.cpp
        src/scsitape.cpp
        src/sndboard.cpp
        src/specialmonitors.cpp
        src/statusline.cpp
        src/tabletlibrary.cpp
        src/test_card.cpp
        src/tinyxml2.cpp
        src/traps.cpp
        src/uaeexe.cpp
        src/uaelib.cpp
        src/uaenative.cpp
        src/uaeresource.cpp
        src/uaeserial.cpp
        src/vm.cpp
        src/x86.cpp
        src/zfile.cpp
        src/zfile_archive.cpp
        src/archivers/7z/7zAlloc.c
        src/archivers/7z/7zArcIn.c
        src/archivers/7z/7zBuf.c
        src/archivers/7z/7zBuf2.c
        src/archivers/7z/7zCrc.c
        src/archivers/7z/7zCrcOpt.c
        src/archivers/7z/7zDec.c
        src/archivers/7z/7zFile.c
        src/archivers/7z/7zStream.c
        src/archivers/7z/Aes.c
        src/archivers/7z/AesOpt.c
        src/archivers/7z/Alloc.c
        src/archivers/7z/Bcj2.c
        src/archivers/7z/Bra.c
        src/archivers/7z/Bra86.c
        src/archivers/7z/BraIA64.c
        src/archivers/7z/CpuArch.c
        src/archivers/7z/Delta.c
        src/archivers/7z/LzFind.c
        src/archivers/7z/Lzma2Dec.c
        src/archivers/7z/Lzma2Enc.c
        src/archivers/7z/Lzma86Dec.c
        src/archivers/7z/Lzma86Enc.c
        src/archivers/7z/LzmaDec.c
        src/archivers/7z/LzmaEnc.c
        src/archivers/7z/LzmaLib.c
        src/archivers/7z/Ppmd7.c
        src/archivers/7z/Ppmd7Dec.c
        src/archivers/7z/Ppmd7Enc.c
        src/archivers/7z/Sha256.c
        src/archivers/7z/Sort.c
        src/archivers/7z/Xz.c
        src/archivers/7z/XzCrc64.c
        src/archivers/7z/XzCrc64Opt.c
        src/archivers/7z/XzDec.c
        src/archivers/7z/XzEnc.c
        src/archivers/7z/XzIn.c
        src/archivers/chd/avhuff.cpp
        src/archivers/chd/bitmap.cpp
        src/archivers/chd/cdrom.cpp
        src/archivers/chd/chd.cpp
        src/archivers/chd/chdcd.cpp
        src/archivers/chd/chdcodec.cpp
        src/archivers/chd/corealloc.cpp
        src/archivers/chd/corefile.cpp
        src/archivers/chd/corestr.cpp
        src/archivers/chd/flac.cpp
        src/archivers/chd/harddisk.cpp
        src/archivers/chd/hashing.cpp
        src/archivers/chd/huffman.cpp
        src/archivers/chd/md5.cpp
        src/archivers/chd/osdcore.cpp
        src/archivers/chd/osdlib_unix.cpp
        src/archivers/chd/osdsync.cpp
        src/archivers/chd/palette.cpp
        src/archivers/chd/posixdir.cpp
        src/archivers/chd/posixfile.cpp
        src/archivers/chd/posixptty.cpp
        src/archivers/chd/posixsocket.cpp
        src/archivers/chd/strconv.cpp
        src/archivers/chd/strformat.cpp
        src/archivers/chd/unicode.cpp
        src/archivers/chd/vecstream.cpp
        src/archivers/chd/utf8proc.c
        src/archivers/dms/crc_csum.cpp
        src/archivers/dms/getbits.cpp
        src/archivers/dms/maketbl.cpp
        src/archivers/dms/pfile.cpp
        src/archivers/dms/tables.cpp
        src/archivers/dms/u_deep.cpp
        src/archivers/dms/u_heavy.cpp
        src/archivers/dms/u_init.cpp
        src/archivers/dms/u_medium.cpp
        src/archivers/dms/u_quick.cpp
        src/archivers/dms/u_rle.cpp
        src/archivers/lha/uae_lha.cpp
        src/archivers/lzx/lzx.cpp
        src/archivers/mp2/kjmp2.cpp
        src/archivers/wrp/warp.cpp
        src/archivers/zip/unzip.cpp
        src/caps/caps_amiberry.cpp
        src/dsp3210/dsp_glue.cpp
        src/dsp3210/DSP3210_emulation.cpp
        src/kbmcu/8048/co8048.cpp
        src/kbmcu/keyboard_mcu_6500_1.cpp
        src/kbmcu/keyboard_mcu_6805.cpp
        src/kbmcu/keyboard_mcu_d8039hlc.cpp
        src/kbmcu/m6805/m68_ops.cpp
        src/kbmcu/m6805/m68emu.cpp
        src/machdep/support.cpp
        src/mame/a2410.cpp
        src/mame/tm34010/tms34010.cpp
        src/osdep/ahi_v1.cpp
        src/osdep/bsdsocket_common.cpp
        src/osdep/bsdsocket_host.cpp
        src/osdep/bsdsocket_wait.cpp
        src/osdep/cda_play.cpp
        src/osdep/charset.cpp
        src/osdep/dpi_handler.cpp
        src/osdep/fsdb_host.cpp
        src/osdep/clipboard.cpp
        src/osdep/clipboard_common.cpp
        src/osdep/clipboard_image.cpp
        src/osdep/clipboard_host.cpp
        src/osdep/amiberry_hardfile.cpp
        src/osdep/keyboard.cpp
        src/osdep/host_detect.cpp
        src/osdep/midi.cpp
        src/osdep/midi_parser.cpp
        src/osdep/perf_monitor.cpp
        src/osdep/amiberry_adpf.cpp
        src/osdep/mhi_host.cpp
        src/osdep/service_transport.cpp
        src/osdep/minigl_display.cpp
        src/osdep/dmabuf_surface.cpp
        src/osdep/mp3decoder.cpp
        src/osdep/picasso96.cpp
        src/osdep/writelog.cpp
        src/osdep/amiberry.cpp
        src/osdep/main.cpp
        src/osdep/amiberry_ipc_socket.cpp
        src/osdep/amiberry_actions.cpp
        src/osdep/amiberry_media.cpp
        src/osdep/imgui/play_content_detection.cpp
        src/osdep/library/detect.cpp
        src/osdep/library/scan.cpp
        src/osdep/library/store.cpp
        src/osdep/library/whd_match.cpp
        src/osdep/amiberry_whdboot.cpp
        src/osdep/amiberry_settings_schema.cpp
        src/osdep/amiberry_filesys.cpp
        src/osdep/amiberry_input.cpp
        src/osdep/input_platform.cpp
        src/osdep/amiberry_gfx.cpp
        src/osdep/display_modes.cpp
        src/osdep/gfx_colors.cpp
        src/osdep/gfx_prefs_check.cpp
        src/osdep/display_catalog.cpp
        src/osdep/gl_overlays.cpp
        src/osdep/gfx_window.cpp
        src/osdep/renderer_factory.cpp
        src/osdep/opengl_renderer.cpp
        src/osdep/sdl_renderer.cpp
        src/osdep/vulkan_renderer.cpp
        src/osdep/crtemu_impl.cpp
        src/osdep/gl_platform.cpp
        src/osdep/external_shader.cpp
        src/osdep/shader_preset.cpp
        src/osdep/gl_capability_classify.cpp
        src/osdep/gl_context_ladder.cpp
        src/osdep/crt_gpu_allowlist.cpp
        src/osdep/amiberry_gui.cpp
        src/osdep/amiberry_mem.cpp
        src/osdep/amiberry_serial.cpp
        src/osdep/amiberry_update.cpp
        src/osdep/amiberry_curl.cpp
        src/osdep/amiberry_update_asset_policy.cpp
        src/osdep/amiberry_uaenet.cpp
        src/osdep/amiberry_whdbooter.cpp
        src/osdep/amiberry_rp9.cpp
        src/osdep/rp9_manifest.cpp
        src/osdep/blkdev_ioctl.cpp
        src/osdep/ioport.cpp
        src/osdep/sigsegv_handler.cpp
        src/osdep/socket.cpp
        src/osdep/registry.cpp
        src/osdep/retroarch.cpp
        src/osdep/vpar.cpp
        src/qemuvga/cirrus_vga.cpp
        src/qemuvga/es1370.cpp
        src/qemuvga/esp.cpp
        src/qemuvga/lsi53c710.cpp
        src/qemuvga/lsi53c895a.cpp
        src/qemuvga/ne2000.cpp
        src/qemuvga/qemu.cpp
        src/qemuvga/qemuuaeglue.cpp
        src/qemuvga/vga.cpp
        src/sounddep/sound.cpp
        src/threaddep/threading.cpp
        src/osdep/settings/settings_chipset.cpp
        src/osdep/settings/settings_memory.cpp
        src/osdep/settings/settings_rom.cpp
        src/osdep/settings/settings_presets.cpp
        src/osdep/settings/settings_cpu.cpp
        src/osdep/settings/settings_display.cpp
        src/osdep/settings/settings_floppy.cpp
        src/osdep/settings/settings_input.cpp
        src/osdep/settings/settings_onscreen.cpp
        src/osdep/settings/settings_misc.cpp
        src/osdep/settings/settings_rtg.cpp
        src/osdep/settings/settings_boards.cpp
        src/osdep/settings/settings_custom_controls.cpp
        src/osdep/settings/settings_hotkeys.cpp
        src/osdep/settings/settings_host.cpp
        src/osdep/settings/settings_expansions.cpp
        src/osdep/settings/settings_filter.cpp
        src/osdep/settings/settings_io.cpp
        src/osdep/settings/settings_registry.cpp
        src/osdep/settings/settings_session.cpp
        src/osdep/settings/settings_mounts.cpp
        src/osdep/settings/settings_sound.cpp
        src/osdep/settings/settings_storage.cpp
        src/osdep/gui/gui_shared.cpp
        src/osdep/on_screen_joystick.cpp
        src/osdep/on_screen_joystick_gl.cpp
        src/newcpu.cpp
        src/newcpu_common.cpp
        src/readcpu.cpp
        src/cpudefs.cpp
        src/cpustbl.cpp
        src/cpummu.cpp
        src/cpummu30.cpp
        src/cpuemu_0.cpp
        src/cpuemu_11.cpp
        src/cpuemu_13.cpp
        src/cpuemu_20.cpp
        src/cpuemu_21.cpp
        src/cpuemu_22.cpp
        src/cpuemu_23.cpp
        src/cpuemu_24.cpp
        src/cpuemu_31.cpp
        src/cpuemu_32.cpp
        src/cpuemu_33.cpp
        src/cpuemu_34.cpp
        src/cpuemu_35.cpp
        src/cpuemu_40.cpp
        src/cpuemu_50.cpp
        src/jit/compemu.cpp
        src/jit/compstbl.cpp
        src/jit/compemu_fpp.cpp
        src/jit/compemu_support.cpp
)

# Suppress pragma-pack warnings for SLIRP network protocol headers
# These are legacy headers with specific struct alignment requirements
set(SLIRP_SOURCES
		src/slirp_uae.cpp
		src/slirp/bootp.cpp
		src/slirp/cksum.cpp
		src/slirp/if.cpp
		src/slirp/ip_icmp.cpp
		src/slirp/ip_input.cpp
		src/slirp/ip_output.cpp
		src/slirp/mbuf.cpp
		src/slirp/misc.cpp
		src/slirp/sbuf.cpp
		src/slirp/slirp.cpp
		src/slirp/slirpdebug.cpp
		src/slirp/socket.cpp
		src/slirp/tcp_input.cpp
		src/slirp/tcp_output.cpp
		src/slirp/tcp_subr.cpp
		src/slirp/tcp_timer.cpp
		src/slirp/tftp.cpp
		src/slirp/udp.cpp
)
# The slirp code (BSD/QEMU heritage) reaches the same memory through unrelated struct
# types: struct ipq and struct ipasfrag share the reassembly links, and tcp/udp overlay
# their headers on struct ip. With type-based alias analysis GCC and Clang may assume
# those accesses do not alias and reorder or forward them; ip_reass() is miscompiled at
# -O2/-O3 and crashes when the first fragment of a datagram to arrive is its last one.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
	set_source_files_properties(${SLIRP_SOURCES} PROPERTIES COMPILE_FLAGS "-Wno-pragma-pack -fno-strict-aliasing")
endif()

 
list(APPEND SOURCE_FILES ${SLIRP_SOURCES})

if(USE_VIDEOGRAB)
	list(APPEND SOURCE_FILES src/osdep/videograb.cpp)
endif()

if(USE_PPC)
	list(APPEND SOURCE_FILES
		src/ppc/ppc.cpp
		src/ppc/ppcd.cpp
	)
endif()

set(IMGUI_GUI_FILES
		src/osdep/imgui/about.cpp
		src/osdep/imgui/chipset.cpp
		src/osdep/imgui/adv_chipset.cpp
		src/osdep/imgui/controller_map.cpp
		src/osdep/imgui/configurations.cpp
		src/osdep/imgui/cpu.cpp
		src/osdep/imgui/custom.cpp
		src/osdep/imgui/diskswapper.cpp
		src/osdep/imgui/display.cpp
		src/osdep/imgui/filter.cpp
		src/osdep/imgui/expansions.cpp
		src/osdep/imgui/floppy.cpp
		src/osdep/imgui/global_settings.cpp
		src/osdep/imgui/hd.cpp
		src/osdep/imgui/hwinfo.cpp
		src/osdep/imgui/input.cpp
		src/osdep/imgui/io.cpp
		src/osdep/imgui/media_request.cpp
		src/osdep/imgui/misc.cpp
		src/osdep/imgui/onscreen.cpp
		src/osdep/imgui/paths.cpp
		src/osdep/imgui/play.cpp
		src/osdep/imgui/play_setup.cpp
		src/osdep/imgui/prio.cpp
		src/osdep/imgui/quickstart.cpp
		src/osdep/imgui/ram.cpp
		src/osdep/imgui/rom.cpp
		src/osdep/imgui/rtg.cpp
		src/osdep/imgui/savestates.cpp
		src/osdep/imgui/sound.cpp
		src/osdep/imgui/themes.cpp
		src/osdep/imgui/whdload.cpp
)

# The ImGui GUI and overlays: native front ends replace them.
if(AMIBERRY_IMGUI)
    message(STATUS "Using ImGui for GUI")
    list(APPEND SOURCE_FILES
            src/osdep/gui/main_window.cpp
            src/osdep/imgui_overlay.cpp
            src/osdep/imgui_osk.cpp
            src/osdep/file_dialog.cpp
            external/ImGuiFileDialog/ImGuiFileDialog.cpp
            ${IMGUI_GUI_FILES})
else()
    message(STATUS "Built without ImGui: the platform's own UI replaces it")
endif()

# 86Box: the x86 bridgeboards, ATonce, DraCo and the RTG video cards. The
# source lists, object libraries and glue wiring live in cmake/86Box.cmake,
# which is included here so its glue sources land in SOURCE_FILES before
# the target below is created.
include(cmake/86Box.cmake)

# FloppyBridge: the loader (floppybridge_lib.cpp, which talks to the plugin
# dylib via dlopen) is always compiled in — disk.cpp and the floppy panel
# reference FloppyBridgeAPI. On iOS the plugin itself is not built (no serial
# ports); the loader reports no bridges available at runtime.
list(APPEND SOURCE_FILES external/floppybridge/src/floppybridge_lib.cpp)

# On Windows, swap POSIX-specific CHD files for Windows equivalents
if(WIN32)
    list(REMOVE_ITEM SOURCE_FILES
        src/archivers/chd/osdlib_unix.cpp
        src/archivers/chd/posixdir.cpp
        src/archivers/chd/posixfile.cpp
        src/archivers/chd/posixptty.cpp
        src/archivers/chd/posixsocket.cpp
    )
    list(APPEND SOURCE_FILES
        src/archivers/chd/osdlib_win32.cpp
        src/archivers/chd/windir.cpp
        src/archivers/chd/winfile.cpp
        src/archivers/chd/winptty.cpp
        src/archivers/chd/winsocket.cpp
    )
endif()

# Test-only builds run the handlers inside the emulator at the first vblank.
# Include the original units from the fixtures to exercise their private APIs.
option(AMIBERRY_HOST_PERMISSION_TESTS "Build the host permission test executable instead of the emulator" OFF)
if(AMIBERRY_HOST_PERMISSION_TESTS)
    foreach(unit cfgfile disk filesys gayle savestate uaelib)
        list(REMOVE_ITEM SOURCE_FILES src/${unit}.cpp)
        list(APPEND SOURCE_FILES tests/host_permissions/${unit}.cpp)
    endforeach()
endif()

if(ANDROID)
    # The in-emulation menu and the launcher's WHDBoot downloader JNI.
    list(APPEND SOURCE_FILES
        src/osdep/android_overlay.cpp
        src/osdep/android_whdboot.cpp
    )
    add_library(${PROJECT_NAME} SHARED ${SOURCE_FILES})
    # Nothing overrides the emulator's own symbols: call and address them
    # directly instead of through the PLT and GOT of a shared library.
    target_link_options(${PROJECT_NAME} PRIVATE "LINKER:-Bsymbolic")
elseif(IOS)
    add_executable(${PROJECT_NAME} MACOSX_BUNDLE ${SOURCE_FILES})
elseif(WIN32)
    add_executable(${PROJECT_NAME} ${SOURCE_FILES})
else()
    add_executable(${PROJECT_NAME} MACOSX_BUNDLE ${SOURCE_FILES})
endif()

# Pre-release flag (integer, usable in C if statements)
if(VERSION_PRE_RELEASE)
    set(AMIBERRY_IS_PRE_RELEASE 1)
else()
    set(AMIBERRY_IS_PRE_RELEASE 0)
endif()

# Build date components (configure-time wall-clock timestamp)
# Temporarily unset SOURCE_DATE_EPOCH so string(TIMESTAMP) returns the
# real build date. Flatpak-builder sets this for reproducible builds,
# which since CMake 3.24 causes string(TIMESTAMP) to return the epoch
# date instead of the current date (see issue #1854).
set(_sde_backup "$ENV{SOURCE_DATE_EPOCH}")
unset(ENV{SOURCE_DATE_EPOCH})
string(TIMESTAMP AMIBERRY_BUILD_YEAR "%Y")
string(TIMESTAMP AMIBERRY_BUILD_MONTH "%m")
string(TIMESTAMP AMIBERRY_BUILD_DAY "%d")
if(NOT "${_sde_backup}" STREQUAL "")
    set(ENV{SOURCE_DATE_EPOCH} "${_sde_backup}")
endif()
# Remove leading zeros for C integer literals
math(EXPR AMIBERRY_BUILD_MONTH_INT "${AMIBERRY_BUILD_MONTH}")
math(EXPR AMIBERRY_BUILD_DAY_INT "${AMIBERRY_BUILD_DAY}")

if (CMAKE_SYSTEM_NAME MATCHES "Darwin" OR IOS OR WIN32)
    set(AMIBERRY_OUTPUT_NAME "${AMIBERRY_DISPLAY_NAME}")
else()
    set(AMIBERRY_OUTPUT_NAME "${PROJECT_NAME}")
endif()

if(WIN32)
    if(AMIBERRY_NATIVE_WINDOWS_UI)
        set(AMIBERRY_WINDOWS_MANIFEST "${CMAKE_SOURCE_DIR}/src/osdep/windows/amiberry.manifest")
    else()
        set(AMIBERRY_WINDOWS_MANIFEST "${CMAKE_SOURCE_DIR}/src/osdep/amiberry.manifest")
    endif()
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
    set(AMIBERRY_WINDOWS_RESOURCE "${CMAKE_CURRENT_BINARY_DIR}/generated/amiberry.rc")
    configure_file(
            "${CMAKE_SOURCE_DIR}/src/osdep/amiberry.rc.in"
            "${AMIBERRY_WINDOWS_RESOURCE}"
            @ONLY
    )
    set_source_files_properties("${AMIBERRY_WINDOWS_RESOURCE}" PROPERTIES
            OBJECT_DEPENDS "${AMIBERRY_WINDOWS_MANIFEST}"
    )
    target_sources(${PROJECT_NAME} PRIVATE "${AMIBERRY_WINDOWS_RESOURCE}")
endif()

# Common bundle properties (shared between macOS and iOS)
set_target_properties(${PROJECT_NAME} PROPERTIES
        OUTPUT_NAME "$<IF:$<BOOL:${AMIBERRY_HOST_PERMISSION_TESTS}>,host-permission-tests,${AMIBERRY_OUTPUT_NAME}>"
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_EXECUTABLE_NAME "${AMIBERRY_DISPLAY_NAME}"
        MACOSX_BUNDLE_INFO_STRING "${AMIBERRY_DISPLAY_NAME} ${AMIBERRY_PRODUCT_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.blitterstudio.Amiberry"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.blitterstudio.Amiberry"
        MACOSX_BUNDLE_LONG_VERSION_STRING ${AMIBERRY_PRODUCT_VERSION}
        MACOSX_BUNDLE_BUNDLE_NAME "Amiberry"
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_COPYRIGHT "© ${AMIBERRY_BUILD_YEAR} Dimitris Panokostas"
)

# Platform-specific bundle overrides
if(IOS)
    # The app icon: an asset catalog Xcode compiles (actool), which adds the
    # icon entries to the Info.plist.
    target_sources(${PROJECT_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/packaging/ios/Assets.xcassets")
    set_source_files_properties("${CMAKE_SOURCE_DIR}/packaging/ios/Assets.xcassets" PROPERTIES
            MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(${PROJECT_NAME} PROPERTIES
            XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/packaging/ios/iOSBundleInfo.plist.in"
            XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
            XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "${AMIBERRY_IOS_DEPLOYMENT_TARGET}"
            XCODE_ATTRIBUTE_SUPPORTS_MACCATALYST "NO"
    )
else()
    # The icon sits at the top of Resources: App Store validation looks for
    # CFBundleIconFile there and does not follow a subfolder path.
    if(APPLE)
        target_sources(${PROJECT_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/data/icon.icns")
        set_source_files_properties("${CMAKE_SOURCE_DIR}/data/icon.icns" PROPERTIES
                MACOSX_PACKAGE_LOCATION Resources)
    endif()
    # IPF disks need the CAPSImage plugin, which the Mac App Store build
    # leaves out (macos/install.cmake): its plist does not claim them.
    if(MACOS_APP_STORE)
        set(AMIBERRY_PLIST_IPF_EXTENSION "")
    else()
        set(AMIBERRY_PLIST_IPF_EXTENSION "<string>ipf</string>")
    endif()
    set_target_properties(${PROJECT_NAME} PROPERTIES
            MACOSX_BUNDLE_ICON_FILE "icon"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/packaging/MacOSXBundleInfo.plist.in"
    )
endif()

# Select entitlements file based on build target
if(IOS)
    # iOS has no libcurl: download_file() comes from NSURLSession here.
    target_sources(${PROJECT_NAME} PRIVATE src/osdep/amiberry_download_ios.mm)
    set(AMIBERRY_ENTITLEMENTS "${CMAKE_SOURCE_DIR}/packaging/ios/Amiberry.entitlements")
    set_target_properties(${PROJECT_NAME} PROPERTIES
        XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${AMIBERRY_ENTITLEMENTS}"
    )
elseif(CMAKE_SYSTEM_NAME MATCHES "Darwin")
    if(MACOS_APP_STORE)
        set(AMIBERRY_ENTITLEMENTS "${CMAKE_SOURCE_DIR}/packaging/macos/Amiberry-AppStore.entitlements")
    else()
        set(AMIBERRY_ENTITLEMENTS "${CMAKE_SOURCE_DIR}/packaging/macos/Amiberry.entitlements")
    endif()
    set_target_properties(${PROJECT_NAME} PROPERTIES
        XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${AMIBERRY_ENTITLEMENTS}"
    )
endif()

# Security-scoped bookmarks for App Store sandbox
if(MACOS_APP_STORE)
    target_sources(${PROJECT_NAME} PRIVATE src/osdep/macos_bookmarks.mm)
endif()

if(CMAKE_SYSTEM_NAME MATCHES "Darwin" AND NOT IOS)
    target_sources(${PROJECT_NAME} PRIVATE
            src/osdep/macos_authopen.cpp
            src/osdep/macos_debugger_console.mm
            src/osdep/macos_window.mm
    )
elseif(NOT IOS AND AMIBERRY_IMGUI)
    target_sources(${PROJECT_NAME} PRIVATE
            src/osdep/imgui_debugger_console.cpp
    )
endif()

foreach(AMIBERRY_INSTALL_DIR IN ITEMS BINDIR DATADIR LIBDIR)
    set(AMIBERRY_INSTALL_${AMIBERRY_INSTALL_DIR}_RELATIVE "${CMAKE_INSTALL_${AMIBERRY_INSTALL_DIR}}")
    if(IS_ABSOLUTE "${AMIBERRY_INSTALL_${AMIBERRY_INSTALL_DIR}_RELATIVE}")
        file(RELATIVE_PATH AMIBERRY_INSTALL_${AMIBERRY_INSTALL_DIR}_RELATIVE
                "${CMAKE_INSTALL_PREFIX}"
                "${AMIBERRY_INSTALL_${AMIBERRY_INSTALL_DIR}_RELATIVE}")
    endif()
    file(TO_CMAKE_PATH "${AMIBERRY_INSTALL_${AMIBERRY_INSTALL_DIR}_RELATIVE}"
            AMIBERRY_INSTALL_${AMIBERRY_INSTALL_DIR}_RELATIVE)
    if(AMIBERRY_INSTALL_${AMIBERRY_INSTALL_DIR}_RELATIVE MATCHES "(^|/)\\.\\.(/|$)")
        message(FATAL_ERROR
                "CMAKE_INSTALL_${AMIBERRY_INSTALL_DIR} must stay inside CMAKE_INSTALL_PREFIX")
    endif()
endforeach()

target_compile_definitions(${PROJECT_NAME} PRIVATE
        _FILE_OFFSET_BITS=64
        AMIBERRY_VERSION="${AMIBERRY_PRODUCT_VERSION}"
        AMIBERRY_VERSION_PRE_RELEASE="${VERSION_PRE_RELEASE}"
        AMIBERRY_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        AMIBERRY_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        AMIBERRY_VERSION_PATCH=${PROJECT_VERSION_PATCH}
        AMIBERRY_IS_PRE_RELEASE=${AMIBERRY_IS_PRE_RELEASE}
        AMIBERRY_BUILD_YEAR=${AMIBERRY_BUILD_YEAR}
        AMIBERRY_BUILD_MONTH=${AMIBERRY_BUILD_MONTH_INT}
        AMIBERRY_BUILD_DAY=${AMIBERRY_BUILD_DAY_INT}
        AMIBERRY_BUILD_DATE="${AMIBERRY_BUILD_YEAR}-${AMIBERRY_BUILD_MONTH}-${AMIBERRY_BUILD_DAY}"
        AMIBERRY_DATADIR="${CMAKE_INSTALL_FULL_DATADIR}/${PROJECT_NAME}"
        AMIBERRY_LIBDIR="${CMAKE_INSTALL_FULL_LIBDIR}/${PROJECT_NAME}"
        AMIBERRY_INSTALL_BINDIR="${AMIBERRY_INSTALL_BINDIR_RELATIVE}"
        AMIBERRY_INSTALL_DATADIR="${AMIBERRY_INSTALL_DATADIR_RELATIVE}"
        AMIBERRY_INSTALL_LIBDIR="${AMIBERRY_INSTALL_LIBDIR_RELATIVE}"
        OSDEP_GFX_PLATFORM_HEADER="gfx_platform_internal_host.h"
        OSDEP_AMIBERRY_PLATFORM_HEADER="amiberry_platform_internal_host.h"
        OSDEP_INPUT_PLATFORM_HEADER="input_platform_internal_host.h"
        OSDEP_GUI_HANDLING_HEADER="gui_handling_platform_host.h"
        CHD_FLAC_PLATFORM_HEADER="flac_platform_internal_host.h"
        SOUND_PLATFORM_HEADER="sound_platform_internal_host.h"
)

# Haiku: <arch/x86_64/signal.h> declares `struct fpu_state` with members
# named cs and ss. 86Box's cpu.h #defines cs/ds/es/ss as register macros,
# which mangles that struct when a system header pulls signal.h in after
# the 86Box headers. Force the struct in first; its include guard keeps it
# from being re-parsed under the macros.
if(CMAKE_SYSTEM_NAME STREQUAL "Haiku" AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
    target_compile_options(${PROJECT_NAME} PRIVATE -include arch/x86_64/signal.h)
endif()

# Haiku executables link non-PIE by default, and its linker rejects the
# local-exec TLS relocations (R_X86_64_TPOFF32) our thread_local variables
# produce when the main program is linked PIE. Keep the executable non-PIE;
# the CAPSImage/floppybridge plugins stay PIC through the global setting.
if(CMAKE_SYSTEM_NAME STREQUAL "Haiku")
    set_target_properties(${PROJECT_NAME} PROPERTIES POSITION_INDEPENDENT_CODE OFF)
endif()

if (CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64" OR CMAKE_SYSTEM_PROCESSOR MATCHES "arm64")
    target_compile_definitions(${PROJECT_NAME} PRIVATE CPU_AARCH64)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
            AND NOT WITH_LTO AND NOT WITH_PGO_GENERATE AND NOT WITH_PGO_USE)
        # Keep Denise's line state addressable through shared section anchors.
        # Pointer analysis here covers only the renderers included by drawing.cpp.
        set_property(SOURCE src/drawing.cpp APPEND PROPERTY COMPILE_OPTIONS
            "$<$<CONFIG:Release>:-fno-data-sections;-fipa-pta>")
    endif()
endif ()

if(WIN32)
    target_compile_definitions(${PROJECT_NAME} PRIVATE UTF8PROC_STATIC USE_STD_FILESYSTEM SDL_MAIN_HANDLED)
endif()

if(IOS)
    target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_IOS)
endif()

# Apply accumulated compile/link options from StandardProjectSettings.cmake
# These are target-specific so they don't leak into FetchContent-ed third-party builds.
target_compile_options(${PROJECT_NAME} PRIVATE ${AMIBERRY_COMPILE_OPTIONS})
if(AMIBERRY_LINK_OPTIONS)
    target_link_options(${PROJECT_NAME} PRIVATE ${AMIBERRY_LINK_OPTIONS})
endif()

# Apply platform-specific include/link paths from StandardProjectSettings.cmake
if(AMIBERRY_PLATFORM_INCLUDE_DIRS)
    target_include_directories(${PROJECT_NAME} PRIVATE ${AMIBERRY_PLATFORM_INCLUDE_DIRS})
endif()
if(AMIBERRY_PLATFORM_LINK_DIRS)
    target_link_directories(${PROJECT_NAME} PRIVATE ${AMIBERRY_PLATFORM_LINK_DIRS})
endif()
# AMIBERRY_PLATFORM_LIBS are linked in Dependencies.cmake after all
# library dependencies, so Windows system libs (ws2_32, winmm, etc.)
# come after static libs that depend on them (enet, etc.).

if(NOT ANDROID AND NOT WIN32
        AND CMAKE_SYSTEM_NAME STREQUAL "FreeBSD"
        AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64|AMD64")
    # FreeBSD x86-64 JIT uses ADDR32 prefix + MAP_32BIT strategy,
    # requiring all code/data in the low 2GB. PIE would break this.
    # Linux/macOS x86-64 use RIP-relative + anchor-based allocation,
    # which is PIE-compatible.
    target_compile_options(${PROJECT_NAME} PRIVATE -fno-pie)
    # Only toolchains that link PIE by default use -no-pie; clang before 24
    # doesn't on FreeBSD and warns that it is unused. Checked on every
    # configure, as CMake doesn't notice a compiler upgraded in place.
    include(CheckCXXSourceCompiles)
    unset(LINKER_USES_NO_PIE CACHE)
    set(CMAKE_REQUIRED_LINK_OPTIONS -no-pie)
    check_cxx_source_compiles("int main() { return 0; }" LINKER_USES_NO_PIE
        FAIL_REGEX "unused.*-no-pie")
    unset(CMAKE_REQUIRED_LINK_OPTIONS)
    if(LINKER_USES_NO_PIE)
        target_link_options(${PROJECT_NAME} PRIVATE -no-pie)
    endif()
elseif(NOT IOS
        AND CMAKE_SYSTEM_NAME STREQUAL "Darwin"
        AND (CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64|AMD64"
             OR CMAKE_OSX_ARCHITECTURES MATCHES "(^|;)x86_64($|;)"))
    # Intel macOS Mach-O binaries normally reserve a 4GB __PAGEZERO segment.
    # The x86-64 JIT needs helper/code buffers within RIP-relative range of
    # globals; fixed __TEXT at 4GB plus a small pagezero leaves usable low
    # address space for those buffers without letting PIE slide globals too low.
    # Keep these scoped to the x86_64 slice so universal builds do not change
    # arm64 image layout.
    set(AMIBERRY_MACOS_X86_LINK_OPTIONS
            "-Wl,-no_pie"
            "-Wl,-segaddr,__TEXT,0x100000000"
            "-Wl,-pagezero_size,0x10000")
    if(CMAKE_OSX_ARCHITECTURES MATCHES ";")
        foreach(AMIBERRY_MACOS_X86_LINK_OPTION IN LISTS AMIBERRY_MACOS_X86_LINK_OPTIONS)
            target_link_options(${PROJECT_NAME} PRIVATE
                    "SHELL:-Xarch_x86_64 ${AMIBERRY_MACOS_X86_LINK_OPTION}")
        endforeach()
    else()
        target_link_options(${PROJECT_NAME} PRIVATE ${AMIBERRY_MACOS_X86_LINK_OPTIONS})
    endif()
elseif(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    # x86_64 JIT is now 64-bit pointer-clean: no longer needs ASLR-disabling
    # linker flags or forced low image base.
    # Mark as GUI application in Release builds to suppress the console
    # window. Debug builds keep the console for convenience.
    # When --log is passed at runtime, main.cpp calls AllocConsole() to
    # create a console on demand.
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        target_link_options(${PROJECT_NAME} PRIVATE -mwindows)
    endif()
endif()

target_include_directories(${PROJECT_NAME} PRIVATE
        src
        src/osdep
        src/include
        src/threaddep
        src/archivers
        external/floppybridge/src
)

if(AMIBERRY_IMGUI)
    target_include_directories(${PROJECT_NAME} PRIVATE external/imgui external/ImGuiFileDialog)
endif()

# When bundling SDL3, set RPATH so the binary finds the co-installed shared libs.
if(BUNDLE_SDL AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(${PROJECT_NAME} PROPERTIES
        INSTALL_RPATH "\$ORIGIN/../${CMAKE_INSTALL_LIBDIR}/${PROJECT_NAME}"
        BUILD_RPATH_USE_ORIGIN ON
    )
endif()

# Install the executable
install(TARGETS ${PROJECT_NAME}
        BUNDLE DESTINATION .
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
