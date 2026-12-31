# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
# Versions as Dolphin numbers its own: a release is the year and month it
# came out (2610: October 2026, the 2.7.0 stable release), and every build
# after it adds the number of commits since that release (2610-123 is 123
# commits on). Makefile.wii counts them from RIFTWII_BASE_TAG, the release's
# git tag. A new release: its YYMM here and its tag there (then -0 builds).
project(Riftwii VERSION 2612 LANGUAGES C CXX)
set(RIFTWII_BASE_TAG "v2611-361")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# MSYS hides usleep in strict C++17 mode unless its default POSIX/BSD
# interfaces are requested. Wii sources exercised by the host mocks use it.
if(MSYS)
    add_compile_definitions(_DEFAULT_SOURCE)
endif()
# The CI sanitizer job (-DRIFTWII_SANITIZE=ON): AddressSanitizer and
# UndefinedBehaviorSanitizer on everything built here, libraries included. An
# undefined-behavior finding stops the test (no-sanitize-recover), so it fails
# the suite instead of scrolling past in the log.
# RIFTWII_SANITIZE_ADDRESS=OFF leaves AddressSanitizer out: it reserves
# address space that the low-memory suites' MAP_32BIT buffers need.
option(RIFTWII_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(RIFTWII_SANITIZE_ADDRESS "With RIFTWII_SANITIZE: include AddressSanitizer" ON)
if(RIFTWII_SANITIZE)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "RIFTWII_SANITIZE needs GCC or Clang")
    endif()
    if(RIFTWII_SANITIZE_ADDRESS)
        set(RIFTWII_SANITIZERS address,undefined)
    else()
        set(RIFTWII_SANITIZERS undefined)
    endif()
    add_compile_options(-fsanitize=${RIFTWII_SANITIZERS} -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
    add_link_options(-fsanitize=${RIFTWII_SANITIZERS})
endif()
find_package(ZLIB REQUIRED)
# Whole upstream sources are compiled through small RiftWii wrappers where
# they need bounded transport/authentication or big-endian adaptation.
add_library(netshare_vendor STATIC
    src/net/netshare_smb.c src/net/netshare_nfs.c src/net/netshare_ntlm.c
    vendor-usmb2/unicode.c vendor-usmb2/hmac-md5.c
    vendor-usmb2/md5.c vendor-usmb2/md4c.c)
target_include_directories(netshare_vendor PRIVATE vendor-usmb2 vendor-unfs4 src/net/compat src/net)
# GCC or Clang only, as the rest of the host library (src/fs/rvz.cpp and
# src/data/cardlog.cpp use GNU attributes too): usmb2.c's unaligned reads
# rely on __attribute__((packed)).
target_compile_options(netshare_vendor PRIVATE -w -fno-strict-aliasing
    -include ${CMAKE_CURRENT_SOURCE_DIR}/src/net/netshare_vendor.h)
add_library(pugixml STATIC vendor-pugixml/src/pugixml.cpp)
target_include_directories(pugixml PUBLIC vendor-pugixml/src)
# Zstandard's decoder only (zstddeclib.c, built from zstd 1.5.7's
# build/single_file_libs), for RVZ images.
add_library(zstddec STATIC vendor-zstd/zstddeclib.c)
target_include_directories(zstddec PUBLIC vendor-zstd)
set_target_properties(zstddec PROPERTIES C_STANDARD 99)
target_compile_options(zstddec PRIVATE -w)
# Freestanding runtime pieces: compiled for the host here so their logic is
# unit-tested, and for PowerPC by the Wii build. No libc, no allocation.
# The resident runtime is built with its RVZ code (RT_RVZ): the tests cover
# both blobs' logic, and without an RVZ state the RVZ code stays out of the
# way. Its Zstandard is the host library here.
add_library(riftwii_runtime STATIC runtime/rtable.c runtime/rtfat.c runtime/rtfs.c runtime/rtgcad.c runtime/rthid.c runtime/rtrvz.c runtime/rtnet.c runtime/rtaes.c runtime/rtshot.c runtime/rtfault.c runtime/rtvsd.c runtime/rtvsdra.c runtime/rtpro.c runtime/rtleave.c runtime/rthome.c runtime/rtgcwii.c runtime/rtslot.c runtime/rtsrc.c runtime/rtshape.c runtime/rtdeliver.c runtime/rtrestart.c runtime/rtnative.c runtime/rtwnet.c
    runtime/resident/rt_hook.c runtime/resident/rt_zstd.c runtime/vsd/vsd_hook.c runtime/gc/gc_rvz.c)
target_sources(riftwii_runtime PRIVATE runtime/rtbytes.h runtime/rtppc.h)
target_include_directories(riftwii_runtime PUBLIC runtime runtime/resident runtime/vsd PRIVATE vendor-zstd runtime/gc)
target_compile_definitions(riftwii_runtime PRIVATE RT_RVZ)
# Share the test-only resident state layout with its host test callers.
target_compile_definitions(riftwii_runtime PUBLIC RT_TEST_BUILD)
# The Wii controller stand-ins' code (#587; the pad builds with RT_PAD_STANDIN),
# which the tests cover; rthome.h's layout follows it, so it is public.
target_compile_definitions(riftwii_runtime PUBLIC RT_PAD_STANDIN)
target_link_libraries(riftwii_runtime PRIVATE zstddec)
set_target_properties(riftwii_runtime PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_compile_options(riftwii_runtime PRIVATE -ffreestanding -fno-builtin -Wall -Wextra -Wpedantic -Werror)
add_library(riftwii STATIC src/patching/patch.cpp src/patching/overlay.cpp src/patching/source.cpp src/patching/apply.cpp src/patching/expand.cpp src/patching/mempatch.cpp src/patching/launch.cpp src/disc/fst.cpp src/disc/disc.cpp src/patching/redirect.cpp src/fs/fragments.cpp src/fs/fat32.cpp src/fs/cardvolume.cpp src/fs/ntfs.cpp src/fs/imagevolume.cpp src/fs/wbfspart.cpp src/fs/wfs.cpp src/fs/wfstitle.cpp src/fs/usbgame.cpp src/data/titles.cpp src/art/canvas.cpp src/disc/dol.cpp src/patching/hook.cpp src/patching/symsearch.cpp src/net/riifs.cpp src/net/riifs_sync.cpp src/net/riifs_plan.cpp src/net/http.cpp src/data/cheats.cpp src/patching/videopatch.cpp src/patching/gamelang.cpp src/patching/riiconfig.cpp src/net/update.cpp src/patching/wfcpatch.cpp src/data/sha1.cpp src/fs/rvz.cpp src/art/coverart.cpp src/art/pngdecode.cpp src/data/settingsfile.cpp src/data/langfile.cpp src/data/playhistory.cpp src/data/playtime.cpp src/data/gametdb.cpp src/data/homebrewmatch.cpp src/patching/returnto.cpp src/patching/launchargs.cpp src/data/cardlog.cpp src/patching/codehook.cpp src/patching/gameconfig.cpp src/art/pngencode.cpp src/data/shotfile.cpp src/art/qrcode.cpp src/data/problemreport.cpp src/data/reportprivacy.cpp src/data/gamefault.cpp src/patching/gxpatches.cpp src/patching/ctgpconfig.cpp src/ctgpr/ctgpapply.cpp src/ctgpr/ctgpefa.cpp src/ctgpr/ctgpfat.cpp src/ctgpr/ctgpfields.cpp src/ctgpr/ctgpfiles.cpp src/ctgpr/ctgpdsa.cpp src/ctgpr/ctgphash.cpp src/ctgpr/ctgpimage.cpp src/ctgpr/ctgplaunch.cpp src/ctgpr/ctgpmmu.cpp src/ctgpr/ctgppackages.cpp src/ctgpr/ctgpsign.cpp src/ctgpr/ctgptables.cpp src/ctgpr/ctgpupdate.cpp src/ctgpr/ctgphashupdate.cpp src/ctgpr/ctgpchain.cpp src/ctgpr/ctgppackwrite.cpp src/ctgpr/ctgpupdater.cpp src/ctgpr/ctgpyaz0.cpp src/ctgpr/ctgpjournal.cpp src/ctgpr/ctgpcheck.cpp src/ctgpr/ctgphashlookup.cpp src/ctgpr/ctgpstage2.cpp src/ctgpr/ctgprowdata.cpp src/ctgpr/ctgpplace.cpp src/art/theme.cpp src/art/skinpaint.cpp src/art/inputicons.cpp src/art/inputicons_data.cpp src/art/disccase_data.cpp src/net/riitag.cpp src/net/dnsquery.cpp src/disc/sysfont.cpp src/disc/brfnt.cpp src/patching/vsdparts.cpp src/patching/vsdbuild.cpp src/art/modart.cpp src/disc/bnr.cpp src/disc/bnrsound.cpp src/art/themepack.cpp src/disc/tpl.cpp src/disc/brlyt.cpp src/disc/brlan.cpp src/disc/wiicrypt.cpp src/disc/discdump.cpp src/data/d2xversion.cpp src/data/nandcheck.cpp src/data/offlinegames.cpp src/art/casecolour.cpp src/patching/extrasbudget.cpp src/patching/wpadlog.cpp src/patching/vcdiff.cpp src/patching/gcoverlay.cpp src/patching/gcrequest.cpp src/patching/gcmempatch.cpp src/patching/gcexecpacks.cpp src/fs/gccard.cpp src/fs/gccard_text.cpp src/fs/gcbackup.cpp src/fs/gcimport.cpp src/fs/gcreal.cpp src/data/gccrash.cpp src/patching/gclayout.cpp src/patching/gcload.cpp src/patching/gcclock.cpp src/disc/gcbanner.cpp src/data/sharednand.cpp src/data/emunand.cpp src/data/nandchannel.cpp src/data/channelchecks.cpp src/data/wadfile.cpp src/data/contentbin.cpp src/data/dlcfiles.cpp src/data/homeorder.cpp src/data/foldernames.cpp src/data/homelist.cpp src/data/imagecache.cpp src/data/vsdbuildcache.cpp src/data/profiles.cpp src/data/namekeys.cpp src/data/gccontrols.cpp src/patching/gcvideo.cpp src/patching/gcfont.cpp src/patching/gcdsp.cpp src/patching/gcreset.cpp src/patching/gcprograms.cpp src/disc/gctgc.cpp src/patching/gcexi.cpp src/patching/gctriforce.cpp src/patching/gcaram.cpp src/data/stashimage.cpp src/data/sha256.cpp src/data/appmeta.cpp src/data/pluginfile.cpp src/patching/osrestart.cpp src/data/textlines.cpp src/fs/zipread.cpp src/art/themelist.cpp src/net/applist.cpp src/patching/padplace.cpp src/patching/codeledger.cpp src/patching/classicroute.cpp src/patching/padfeatures.cpp src/data/priiloaderboot.cpp src/patching/padseg.cpp src/net/netplayconfig.cpp src/net/netlobby.cpp src/patching/gcnetsearch.cpp
    src/net/appcatalog.cpp src/disc/gcdiscs.cpp src/data/ghcheats.cpp src/patching/returnstub.cpp src/data/channelupdate.cpp src/fs/sdhotplug.cpp src/fs/sdwrite.cpp src/disc/wiisound.cpp src/disc/wiisequence.cpp src/data/nandlist.cpp src/data/ctgprsave.cpp src/art/ratingmark.cpp src/data/parental.cpp src/data/musiclist.cpp src/data/streamformat.cpp src/data/emulatorfile.cpp src/data/wiiflowplugin.cpp src/art/emulatorart.cpp src/art/emulatorbanner.cpp src/art/picturepick.cpp src/data/hidconfig.cpp src/data/hidimport.cpp src/data/builtinpads.cpp src/data/builtinpads_data.cpp src/data/builtinpads_text.cpp src/data/timetext.cpp src/data/codemods.cpp src/data/modcover.cpp src/data/gamepage.cpp src/data/loaderfiles.cpp src/data/reservedfolders.cpp src/data/padcal.cpp src/patching/hbmsearch.cpp src/patching/sdhcdriver.cpp src/patching/codescan.cpp src/art/storeicons.cpp src/data/miidb.cpp src/patching/padlayout.cpp)
target_include_directories(riftwii PUBLIC include PRIVATE runtime/gc)
target_sources(riftwii PRIVATE src/data/playerorder.cpp)
target_sources(riftwii PRIVATE src/data/nandwrite.cpp)
target_sources(riftwii PRIVATE src/data/mem2ledger.cpp)
target_sources(riftwii PRIVATE src/data/logtext.cpp)
target_sources(riftwii PRIVATE src/data/menuheap.cpp)
target_sources(riftwii PRIVATE src/fs/usbscan.cpp src/fs/usbdrive.cpp)
target_sources(riftwii PRIVATE src/patching/wiinetsearch.cpp src/patching/motionplus.cpp src/net/wiinetconfig.cpp)
target_sources(riftwii PRIVATE src/net/netplaypacks.cpp)
target_sources(riftwii PRIVATE src/net/netplaysave.cpp)

target_sources(riftwii PRIVATE src/net/netshare.cpp src/net/netshare_client.cpp src/net/gclan.cpp src/net/meet.cpp src/net/roomlist.cpp)
target_sources(riftwii PRIVATE src/net/gcrouter.cpp)
target_include_directories(riftwii PRIVATE vendor-usmb2 vendor-unfs4)
target_link_libraries(riftwii PRIVATE netshare_vendor)
if(WIN32)
    target_link_libraries(riftwii PRIVATE ws2_32)
endif()
target_sources(riftwii PRIVATE src/net/savelist.cpp src/fs/saveinstall.cpp src/fs/saveinflate.cpp src/fs/netsavekeep.cpp)
target_link_libraries(riftwii PRIVATE pugixml zstddec ZLIB::ZLIB PUBLIC riftwii_runtime)
target_compile_options(riftwii PRIVATE -Wall -Wextra -Wpedantic -Werror)
# Host tool: the IPC search on a dumped main.dol (tools/ipcscan.cpp).
add_executable(ipcscan tools/ipcscan.cpp)
target_link_libraries(ipcscan PRIVATE riftwii)
# Host tool: every controller finder over dumped game programs, one line each,
# to compare against a saved run before a finder change (tools/finderscan.cpp).
add_executable(finderscan tools/finderscan.cpp)
target_link_libraries(finderscan PRIVATE riftwii)

# Host tool: an RVZ's verdict and the stub d2x would boot (tools/rvzstub.cpp).
add_executable(rvzstub tools/rvzstub.cpp tools/streamsource.hpp)
target_link_libraries(rvzstub PRIVATE riftwii)
# Host tool: the memory-card EXI finder on a GameCube ISO or RVZ (tools/gc_exi_scan.cpp).
add_executable(gc_exi_scan tools/gc_exi_scan.cpp tools/streamsource.hpp)
target_link_libraries(gc_exi_scan PRIVATE riftwii)
# Host tool: a game's banner and icon, drawn as RiftWii draws them (tools/bannerdump.cpp).
add_executable(bannerdump tools/bannerdump.cpp tools/streamsource.hpp)
target_link_libraries(bannerdump PRIVATE riftwii)
# Host tool: the theme kit's template pictures and starter theme.ini
# (tools/theme_kit.cpp, packed by tools/make_theme_kit.py).
add_executable(theme_kit tools/theme_kit.cpp)
target_link_libraries(theme_kit PRIVATE riftwii)
# Reads a built apps.json as the Wii does (tools/app_list.py --check-tool).
add_executable(app_list_check tools/app_list_check.cpp)
add_executable(save_list_check tools/save_list_check.cpp)
target_link_libraries(save_list_check PRIVATE riftwii)
target_link_libraries(app_list_check PRIVATE riftwii)
add_executable(menusound_list tools/menusound_list.cpp)
target_link_libraries(menusound_list PRIVATE riftwii)
add_executable(menusound_render tools/menusound_render.cpp)
target_link_libraries(menusound_render PRIVATE riftwii)
# Keep the timing baseline separate from the production library: both walkers
# use the runtime's size optimization even in a default host configuration.
add_executable(redirect_bench tools/redirect_bench.cpp tests/redirect_legacy.c runtime/rtable.c)
target_include_directories(redirect_bench PRIVATE runtime)
set_target_properties(redirect_bench PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
target_compile_options(redirect_bench PRIVATE -Os -Wall -Wextra -Wpedantic -Werror)
include(CTest)
if(BUILD_TESTING)
    add_executable(usbscanlimit_tests tests/usbscanlimit_tests.cpp wii/storage/usbscanlimit.cpp)
    target_include_directories(usbscanlimit_tests PRIVATE tests/usbscan_mock wii/storage)
    target_link_libraries(usbscanlimit_tests PRIVATE riftwii)
    target_compile_options(usbscanlimit_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME usbscanlimit COMMAND usbscanlimit_tests)
    add_executable(playerassign_tests tests/playerassign_tests.cpp wii/controllers/playerassign.cpp)
    target_include_directories(playerassign_tests PRIVATE
        tests/playerassign_mock wii/controllers wii/launch wii/core wii/storage)
    target_link_libraries(playerassign_tests PRIVATE riftwii)
    target_compile_options(playerassign_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME playerassign COMMAND playerassign_tests)

    add_executable(saves_tests tests/saves_tests.cpp)
    target_link_libraries(saves_tests PRIVATE riftwii ZLIB::ZLIB)
    target_compile_options(saves_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME saves COMMAND saves_tests)
    # Build the actual wlog C path three ways, as Makefile.runtime does.
    # Renamed entries let one test compare the same traffic and saved bytes.
    foreach(mode full trace translate)
        add_library(wlog_${mode}_host OBJECT runtime/wlog/wlog_hook.c)
        target_include_directories(wlog_${mode}_host PRIVATE runtime)
        set_target_properties(wlog_${mode}_host PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
        foreach(entry on_print on_exit on_ioctlv after_ioctlv on_bt)
            target_compile_definitions(wlog_${mode}_host PRIVATE wlog_${entry}=wlog_${mode}_${entry})
        endforeach()
        if(mode STREQUAL "trace")
            target_compile_definitions(wlog_${mode}_host PRIVATE RT_WLOG_TRACE_ONLY)
        elseif(mode STREQUAL "translate")
            target_compile_definitions(wlog_${mode}_host PRIVATE RT_WLOG_TRANSLATE_ONLY)
        endif()
        target_compile_options(wlog_${mode}_host PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endforeach()
    add_executable(wlogblob_tests tests/wlogblob_tests.cpp wii/hooks/wpadhook.cpp
        $<TARGET_OBJECTS:wlog_full_host> $<TARGET_OBJECTS:wlog_trace_host> $<TARGET_OBJECTS:wlog_translate_host>)
    target_include_directories(wlogblob_tests PRIVATE tests/wlog_mock tests/wii_mock tests/stash_mock wii/hooks wii/core wii/controllers)
    target_link_libraries(wlogblob_tests PRIVATE riftwii)
    target_compile_options(wlogblob_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME wlogblob COMMAND wlogblob_tests)
    set_tests_properties(wlogblob PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(smallblob_tests tests/smallblob_tests.cpp tests/shotjob_model.c
        tests/stub_model.c tests/legacy_stub_model.c tests/fault_model.c tests/legacy_fault_model.c
        tests/legacy_shotjob_model.c tests/fixtures/small-blobs/legacy_rtshot.c
        tests/fixtures/small-blobs/legacy_rtfault.c)
    target_include_directories(smallblob_tests PRIVATE include runtime tests)
    target_link_libraries(smallblob_tests PRIVATE riftwii_runtime)
    target_compile_options(smallblob_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME smallblob COMMAND smallblob_tests)
    set_tests_properties(smallblob PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(gccardruntime_tests tests/gccardruntime_tests.cpp runtime/gc/gc_bba.c runtime/gc/gc_bbanet.c)
    target_include_directories(gccardruntime_tests PRIVATE runtime runtime/gc)
    target_compile_options(gccardruntime_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME gccardruntime COMMAND gccardruntime_tests)
    add_executable(spinetext_tests tests/spinetext_tests.cpp)
    target_include_directories(spinetext_tests PRIVATE wii/menu)
    target_compile_options(spinetext_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME spinetext COMMAND spinetext_tests)
    add_executable(emunandio_tests tests/emunandio_tests.cpp wii/storage/emunandmanage.cpp wii/storage/sharednandfind.cpp)
    target_include_directories(emunandio_tests PRIVATE
        tests/emunand_mock tests/movedchannels_mock wii/storage wii/core wii/launch)
    target_link_libraries(emunandio_tests PRIVATE riftwii)
    target_compile_options(emunandio_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/emunandio-test")
    add_test(NAME emunandio COMMAND emunandio_tests)
    set_tests_properties(emunandio PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/emunandio-test")
    add_executable(sharednandfind_tests tests/sharednandfind_tests.cpp wii/storage/sharednandfind.cpp)
    target_include_directories(sharednandfind_tests PRIVATE wii/storage wii/core)
    target_link_libraries(sharednandfind_tests PRIVATE riftwii)
    target_compile_options(sharednandfind_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/sharednandfind-test")
    add_test(NAME sharednandfind COMMAND sharednandfind_tests)
    set_tests_properties(sharednandfind PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/sharednandfind-test")
    add_executable(wadinstall_tests tests/wadinstall_tests.cpp wii/storage/wadinstall.cpp
        wii/storage/wadfolder.cpp wii/core/textfile.cpp)
    target_include_directories(wadinstall_tests PRIVATE
        tests/movedchannels_mock tests/wii_mock wii/storage wii/core wii/menu wii/launch runtime)
    target_link_libraries(wadinstall_tests PRIVATE riftwii)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CYGWIN OR MSYS OR MINGW)
        target_link_options(wadinstall_tests PRIVATE -Wl,--wrap=rename,--wrap=fwrite)
        target_compile_definitions(wadinstall_tests PRIVATE RIFTWII_TEST_WRAP_RENAME)
    endif()
    target_compile_options(wadinstall_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/wadinstall-test")
    add_test(NAME wadinstall COMMAND wadinstall_tests)
    set_tests_properties(wadinstall PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/wadinstall-test")
    # A player's file saved whole or not at all (ReplaceWholeFile), with each
    # rename failing on purpose where the linker can wrap it.
    add_executable(textfile_tests tests/textfile_tests.cpp wii/core/textfile.cpp)
    target_include_directories(textfile_tests PRIVATE tests/wii_mock wii/core)
    target_link_libraries(textfile_tests PRIVATE riftwii)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CYGWIN OR MSYS OR MINGW)
        # fread too, to make a read stop short. No _FORTIFY_SOURCE, which at
        # -O2 may route fread through glibc's checked copy past the wrap.
        target_link_options(textfile_tests PRIVATE -Wl,--wrap=rename,--wrap=fread)
        target_compile_definitions(textfile_tests PRIVATE RIFTWII_TEST_WRAP_RENAME)
        target_compile_options(textfile_tests PRIVATE -U_FORTIFY_SOURCE)
    endif()
    target_compile_options(textfile_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/textfile-test")
    add_test(NAME textfile COMMAND textfile_tests)
    set_tests_properties(textfile PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/textfile-test")
    # The real drive-scan lifecycle, with workers and network jobs stepped by the test.
    add_executable(homescan_tests tests/homescan_tests.cpp wii/menu/homescan.cpp wii/core/mem1tail.c)
    target_include_directories(homescan_tests PRIVATE
        tests/homescan_mock tests/movedchannels_mock tests/wii_mock tests/usbkeyboard_mock
        wii/menu wii/core wii/storage wii/online wii/launch runtime)
    target_link_libraries(homescan_tests PRIVATE riftwii)
    target_compile_options(homescan_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME homescan COMMAND homescan_tests)
    add_test(NAME homescan_leaving COMMAND homescan_tests leaving)
    # Translated credits use the Wii's real wrapping code, with a stand-in
    # stash that holds only a credits paragraph.
    add_executable(credits_tests tests/credits_tests.cpp wii/menu/credits.cpp)
    target_include_directories(credits_tests PRIVATE include tests/movedchannels_mock wii/menu wii/core)
    target_compile_definitions(credits_tests PRIVATE RIFTWII_VERSION="test")
    target_compile_options(credits_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME credits COMMAND credits_tests)
    add_executable(startupnote_tests tests/startupnote_tests.cpp)
    target_link_libraries(startupnote_tests PRIVATE riftwii)
    add_test(NAME startupnote COMMAND startupnote_tests)
    # Offline tool tests, the project rules' own (tools/ci_rules.py) and
    # host harnesses for the GameCube loader.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        foreach(suite app_list channel_package ci_jobs ingame_mem1 issue_triage mod_list release_notes waitfor)
            add_test(NAME ${suite} COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/${suite}_tests.py)
        endforeach()
        add_test(NAME save_list COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/test_save_list.py)
        # The project rules' own tests and the RiiFS test server's.
        foreach(suite ci_rules riifs_server)
            add_test(NAME ${suite} COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/${suite}_tests.py)
        endforeach()
        # devkitPro's MSYS Python has no Pillow package. Use the Windows
        # Python launcher there, as for the other artwork tools.
        set(theme_python ${Python3_EXECUTABLE})
        if(MSYS)
            find_program(python_launcher py)
            if(python_launcher)
                set(theme_python ${python_launcher} -3)
            endif()
        endif()
        add_test(NAME shrink_theme_pictures COMMAND ${theme_python} ${CMAKE_SOURCE_DIR}/tests/shrink_theme_pictures_tests.py)
        set_tests_properties(shrink_theme_pictures PROPERTIES SKIP_RETURN_CODE 77)
        foreach(suite gc_card_load gc_dol_load gc_fst_read)
            add_test(NAME ${suite} COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/${suite}_test.py
                --cxx ${CMAKE_CXX_COMPILER})
        endforeach()
    endif()
    add_executable(nandpermissions_tests tests/nandpermissions_tests.cpp wii/launch/nandpermissions.cpp)
    target_include_directories(nandpermissions_tests PRIVATE
        tests/nandpermissions_mock tests/movedchannels_mock tests/installer_mock tests/wii_mock wii/launch wii/core)
    find_package(Threads REQUIRED)
    target_link_libraries(nandpermissions_tests PRIVATE riftwii Threads::Threads)
    add_test(NAME nandpermissions COMMAND nandpermissions_tests)
    # Hardware access kept over an IOS reload, and put back when it fails.
    add_executable(keepaccess_tests tests/keepaccess_tests.cpp)
    target_include_directories(keepaccess_tests PRIVATE tests/installer_mock channel/common)
    # The channel deliberately casts between Wii pointers and 32-bit addresses.
    target_compile_options(keepaccess_tests PRIVATE -Wall -Wextra -Werror -Wno-int-to-pointer-cast)
    add_test(NAME keepaccess COMMAND keepaccess_tests)
    set_tests_properties(keepaccess PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(nandpermissions PROPERTIES SKIP_RETURN_CODE 77)
    target_compile_options(startupnote_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_compile_options(nandpermissions_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    # The SD channel cleanup itself, with NAND mocks and failed FAT renames.
    add_executable(movedchannels_tests tests/movedchannels_tests.cpp wii/storage/movedchannels.cpp)
    target_include_directories(movedchannels_tests PRIVATE
        tests/movedchannels_mock tests/wii_mock wii/storage wii/core wii/menu wii/launch)
    target_link_libraries(movedchannels_tests PRIVATE riftwii)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CYGWIN OR MSYS OR MINGW)
        target_link_options(movedchannels_tests PRIVATE -Wl,--wrap=rename)
        target_compile_definitions(movedchannels_tests PRIVATE RIFTWII_TEST_WRAP_RENAME)
    endif()
    target_compile_options(movedchannels_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/movedchannels-test")
    add_test(NAME movedchannels COMMAND movedchannels_tests)
    set_tests_properties(movedchannels PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/movedchannels-test")
    # Start at power-on, with a stand-in for the Wii's memory that can fail.
    add_executable(poweronboot_tests tests/poweronboot_tests.cpp wii/storage/poweronboot.cpp)
    target_include_directories(poweronboot_tests PRIVATE
        tests/movedchannels_mock tests/wii_mock wii/storage wii/core wii/online wii/launch)
    target_link_libraries(poweronboot_tests PRIVATE riftwii)
    target_compile_options(poweronboot_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/poweronboot-test")
    add_test(NAME poweronboot COMMAND poweronboot_tests)
    set_tests_properties(poweronboot PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/poweronboot-test")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # Refuse each optional artwork buffer after a download, in turn.
        # MSYS replaces malloc through its C++ runtime too, which makes
        # the linker's wrapper recurse rather than simulate a refusal.
        add_executable(covermemory_tests tests/covermemory_tests.cpp)
        target_link_libraries(covermemory_tests PRIVATE riftwii)
        target_link_options(covermemory_tests PRIVATE -Wl,--wrap=malloc)
        target_compile_options(covermemory_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME covermemory COMMAND covermemory_tests)
        # The loader-write scan's note of a long list's jumps, refused.
        add_executable(codebuildmemory_tests tests/codebuildmemory_tests.cpp)
        target_link_libraries(codebuildmemory_tests PRIVATE riftwii)
        target_link_options(codebuildmemory_tests PRIVATE -Wl,--wrap=malloc)
        target_compile_options(codebuildmemory_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME codebuildmemory COMMAND codebuildmemory_tests)
        # Each of a held write's requests for memory, refused.
        add_executable(heldwritesmemory_tests tests/heldwritesmemory_tests.cpp)
        target_link_libraries(heldwritesmemory_tests PRIVATE riftwii)
        target_link_options(heldwritesmemory_tests PRIVATE -Wl,--wrap=malloc)
        target_compile_options(heldwritesmemory_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME heldwritesmemory COMMAND heldwritesmemory_tests)
        set_tests_properties(covermemory PROPERTIES
            PASS_REGULAR_EXPRESSION "Art conversion handles every refused buffer")
    endif()
    # The production GameTDB caller and its disk cache, with no network or UI.
    add_executable(gameinfo_tests tests/gameinfo_tests.cpp wii/online/gameinfo.cpp wii/core/textfile.cpp)
    target_include_directories(gameinfo_tests PRIVATE wii/online wii/core)
    target_link_libraries(gameinfo_tests PRIVATE riftwii ZLIB::ZLIB)
    target_compile_options(gameinfo_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    # Keep sd:/ fixture paths away from other suites and the source tree.
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/gameinfo-test")
    add_test(NAME gameinfo COMMAND gameinfo_tests)
    set_tests_properties(gameinfo PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/gameinfo-test")
    # The Rift Store's installs, with a folder for the card and a stand-in for
    # RiftWii's side of the plugin.
    add_executable(appstore_tests tests/appstore_tests.cpp plugins/appstore/storedata.cpp)
    target_include_directories(appstore_tests PRIVATE plugins/appstore plugins/common)
    target_link_libraries(appstore_tests PRIVATE riftwii ZLIB::ZLIB)
    target_compile_options(appstore_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/appstore-test")
    add_test(NAME appstore COMMAND appstore_tests)
    set_tests_properties(appstore PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/appstore-test")
    # The Rift Store's installs, stopped at every step in turn, on a card
    # that is a folder.
    add_executable(storemoves_tests tests/storemoves_tests.cpp plugins/appstore/storedata.cpp)
    target_include_directories(storemoves_tests PRIVATE plugins/appstore plugins/common)
    target_link_libraries(storemoves_tests PRIVATE riftwii ZLIB::ZLIB)
    target_compile_options(storemoves_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/storemoves-test")
    add_test(NAME storemoves COMMAND storemoves_tests)
    set_tests_properties(storemoves PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/storemoves-test")
    # Exercise game deletion against an isolated card and mocked USB writes.
    add_executable(gamefiles_tests tests/gamefiles_tests.cpp wii/storage/gamefiles.cpp)
    target_include_directories(gamefiles_tests PRIVATE wii/storage wii/core wii/launch runtime)
    target_link_libraries(gamefiles_tests PRIVATE riftwii)
    target_compile_options(gamefiles_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/gamefiles-test")
    add_test(NAME gamefiles COMMAND gamefiles_tests)
    set_tests_properties(gamefiles PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/gamefiles-test")
    add_executable(channel_dolboot_tests tests/channel_dolboot_tests.c)
    target_include_directories(channel_dolboot_tests PRIVATE tests/channel_mock)
    # The channel deliberately casts between Wii pointers and 32-bit addresses.
    target_compile_options(channel_dolboot_tests PRIVATE -Wall -Wextra -Werror
        -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast)
    add_test(NAME channel_dolboot COMMAND channel_dolboot_tests)
    set_tests_properties(channel_dolboot PROPERTIES SKIP_RETURN_CODE 77)
    # RiiFS discovery against a clock and socket mocks, including a UDP flood.
    add_executable(netsock_tests tests/netsock_tests.cpp wii/online/netsock.cpp src/net/dnsquery.cpp)
    target_include_directories(netsock_tests PRIVATE tests/netsock_mock tests/wii_mock include wii/online wii/core)
    target_compile_options(netsock_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME netsock COMMAND netsock_tests)
    # The GameCube LAN room's host flow against a fake meeting server that
    # refuses socket addresses labelled with 16 bytes, as a real Wii does.
    add_executable(meetsession_tests tests/meetsession_tests.cpp wii/online/meetsession.cpp)
    target_include_directories(meetsession_tests BEFORE PRIVATE tests/meetsession_mock)
    target_include_directories(meetsession_tests PRIVATE include wii/online)
    target_link_libraries(meetsession_tests PRIVATE riftwii)
    target_compile_options(meetsession_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME meetsession COMMAND meetsession_tests)
    # The random pool against a made-up console and card: bytes taken before
    # the start's own call, and a seed file that cannot be read.
    add_executable(entropy_tests tests/entropy_tests.cpp wii/online/entropy.cpp
        vendor-bearssl/src/hash/sha2small.c vendor-bearssl/src/codec/dec32be.c vendor-bearssl/src/codec/enc32be.c)
    target_include_directories(entropy_tests BEFORE PRIVATE tests/entropy_mock)
    target_include_directories(entropy_tests PRIVATE include wii/online vendor-bearssl/inc vendor-bearssl/src)
    target_compile_options(entropy_tests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wpedantic -Werror>)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/entropy-test")
    add_test(NAME entropy COMMAND entropy_tests)
    set_tests_properties(entropy PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/entropy-test")
    # The public room list's turn on the network's thread: it waits for the
    # update pack and stops the jobs that can be stopped.
    add_executable(roomfetch_tests tests/roomfetch_tests.cpp wii/online/roomfetch.cpp)
    target_include_directories(roomfetch_tests BEFORE PRIVATE tests/meetsession_mock)
    target_include_directories(roomfetch_tests PRIVATE include wii/online)
    find_package(Threads REQUIRED)
    target_link_libraries(roomfetch_tests PRIVATE riftwii Threads::Threads)
    target_compile_options(roomfetch_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME roomfetch COMMAND roomfetch_tests)
    # The in-memory HTTP client's body limits, against a fragmented response.
    add_executable(httpmem_tests tests/httpmem_tests.cpp wii/online/httpmem.cpp)
    target_include_directories(httpmem_tests PRIVATE tests/netsock_mock tests/wii_mock wii/online)
    target_link_libraries(httpmem_tests PRIVATE riftwii)
    target_compile_options(httpmem_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME httpmem COMMAND httpmem_tests)
    # Use the plugin's actual Zstandard shim against a mocked host table,
    # without its libc replacements or a second decoder defining the API.
    add_executable(rwpzstd_tests tests/rwpzstd_tests.cpp plugins/common/rwpzstd.cpp)
    target_include_directories(rwpzstd_tests PRIVATE include plugins/common src/fs vendor-zstd)
    target_compile_options(rwpzstd_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME rwpzstd COMMAND rwpzstd_tests)
    # The physical-card adapter against EXI mocks: ownership and failure cleanup.
    add_executable(gcrealcard_io_tests tests/gcrealcard_io_tests.cpp wii/storage/gcrealcard.cpp)
    target_include_directories(gcrealcard_io_tests PRIVATE tests/gcreal_mock include wii/storage)
    target_compile_options(gcrealcard_io_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME gcrealcard_io COMMAND gcrealcard_io_tests)
    add_test(NAME gcrealcard_nomem1 COMMAND gcrealcard_io_tests no-mem1)
    # Exercise the menu's real budget calculation without requiring a Wii
    # build. These headers stand in for bin2o's generated blob declarations.
    set(memorybudget_blobs riftwii_fault_bin riftwii_pad_sizes riftwii_vsd_bin)
    foreach(blob IN LISTS memorybudget_blobs)
        file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/memorybudget_mock/${blob}.h"
            CONTENT "#include \"memorybudget_blobs.hpp\"\n")
    endforeach()
    add_executable(memorybudget_tests tests/memorybudget_tests.cpp wii/menu/memorybudget.cpp)
    target_include_directories(memorybudget_tests PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}/memorybudget_mock" tests/memorybudget_mock tests/stash_mock
        wii/menu wii/core wii/controllers wii/launch wii/storage wii/online
        runtime/resident runtime/pad runtime/shot runtime/fault runtime/vsd vendor-zstd)
    target_link_libraries(memorybudget_tests PRIVATE riftwii)
    target_compile_options(memorybudget_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME memorybudget COMMAND memorybudget_tests)
    # The Wii Remote + Nunchuk form (#587): rtgcwii.c and rthome.c built
    # again with its define, as the pad builds that carry it are.
    add_executable(gcwii_nunchuk_tests tests/gcwii_nunchuk_tests.cpp runtime/rtgcwii.c runtime/rtslot.c runtime/rtsrc.c runtime/rtshape.c runtime/rtdeliver.c runtime/rthome.c)
    target_include_directories(gcwii_nunchuk_tests PRIVATE runtime)
    target_compile_definitions(gcwii_nunchuk_tests PRIVATE RT_PAD_STANDIN RT_PAD_FORM_NUNCHUK)
    target_compile_options(gcwii_nunchuk_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME gcwii_nunchuk COMMAND gcwii_nunchuk_tests)
    add_executable(gcwii_sideways_tests tests/gcwii_sideways_tests.cpp runtime/rtgcwii.c runtime/rtslot.c runtime/rtsrc.c runtime/rtshape.c runtime/rtdeliver.c runtime/rthome.c)
    target_include_directories(gcwii_sideways_tests PRIVATE runtime)
    target_compile_definitions(gcwii_sideways_tests PRIVATE RT_PAD_STANDIN RT_PAD_FORM_SIDEWAYS)
    target_compile_options(gcwii_sideways_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME gcwii_sideways COMMAND gcwii_sideways_tests)
    # Slot ownership (runtime/rtslot.h): the stand-in restructure's spec,
    # one test per past review finding.
    add_executable(rtslot_tests tests/rtslot_tests.cpp runtime/rtslot.c)
    target_include_directories(rtslot_tests PRIVATE runtime)
    target_compile_options(rtslot_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME rtslot COMMAND rtslot_tests)
    # The GameCube Broadband Adapter's device model (runtime/gc/gc_bba.h,
    # docs/GCNET.md stage 1).
    add_executable(gcbba_tests tests/gcbba_tests.cpp runtime/gc/gc_bba.c)
    target_include_directories(gcbba_tests PRIVATE runtime runtime/gc)
    target_compile_options(gcbba_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME gcbba COMMAND gcbba_tests)
    # The GameCube Broadband Adapter's LAN wrapping and peer table
    # (runtime/gc/gc_bbanet.h, docs/GCNET.md stage 3).
    add_executable(gcbbanet_tests tests/gcbbanet_tests.cpp runtime/gc/gc_bbanet.c)
    target_include_directories(gcbbanet_tests PRIVATE runtime runtime/gc)
    target_compile_options(gcbbanet_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME gcbbanet COMMAND gcbbanet_tests)
    add_executable(gcnetplay_tests tests/gcnetplay_tests.cpp runtime/gc/gc_netplay.c)
    target_include_directories(gcnetplay_tests PRIVATE runtime/gc)
    target_link_libraries(gcnetplay_tests PRIVATE riftwii)
    target_compile_options(gcnetplay_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME gcnetplay COMMAND gcnetplay_tests)
    add_test(NAME gcnetplay_periodic_queue COMMAND gcnetplay_tests periodic-queue)
    add_executable(wiinetplay_tests tests/wiinetplay_tests.cpp)
    target_include_directories(wiinetplay_tests PRIVATE runtime)
    target_link_libraries(wiinetplay_tests PRIVATE riftwii)
    target_compile_options(wiinetplay_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME wiinetplay COMMAND wiinetplay_tests)
    add_executable(motionplus_tests tests/motionplus_tests.cpp)
    target_include_directories(motionplus_tests PRIVATE runtime)
    target_link_libraries(motionplus_tests PRIVATE riftwii)
    target_compile_options(motionplus_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME motionplus COMMAND motionplus_tests)
    add_executable(wiinet_sim tools/wiinet_sim.cpp)
    target_include_directories(wiinet_sim PRIVATE runtime)
    target_link_libraries(wiinet_sim PRIVATE riftwii)
    add_test(NAME wiinet_sim COMMAND wiinet_sim 1)
    add_executable(wiinetwatch_tests tests/wiinetwatch_tests.cpp)
    target_include_directories(wiinetwatch_tests PRIVATE runtime)
    target_link_libraries(wiinetwatch_tests PRIVATE riftwii)
    target_compile_options(wiinetwatch_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME wiinetwatch COMMAND wiinetwatch_tests)
    add_executable(netplaypacks_tests tests/netplaypacks_tests.cpp)
    target_link_libraries(netplaypacks_tests PRIVATE riftwii)
    target_compile_options(netplaypacks_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME netplaypacks COMMAND netplaypacks_tests)
    add_executable(netplaysave_tests tests/netplaysave_tests.cpp)
    target_link_libraries(netplaysave_tests PRIVATE riftwii)
    target_compile_options(netplaysave_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME netplaysave COMMAND netplaysave_tests)
    add_executable(netsavekeep_tests tests/netsavekeep_tests.cpp)
    target_link_libraries(netsavekeep_tests PRIVATE riftwii)
    target_compile_options(netsavekeep_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME netsavekeep COMMAND netsavekeep_tests)
    add_executable(gcrouter_tests tests/gcrouter_tests.cpp)
    target_link_libraries(gcrouter_tests PRIVATE riftwii)
    add_test(NAME gcrouter COMMAND gcrouter_tests)
    # Local DHCP responder for the GameCube Broadband Adapter
    # (runtime/gc/gc_bbadhcp.h, docs/GCNET.md stage 4).
    add_executable(gcbbadhcp_tests tests/gcbbadhcp_tests.cpp runtime/gc/gc_bbadhcp.c)
    target_include_directories(gcbbadhcp_tests PRIVATE runtime/gc)
    target_compile_options(gcbbadhcp_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME gcbbadhcp COMMAND gcbbadhcp_tests)
    # Slots RiftWii reads itself (runtime/rtslot.h, #658): each past review
    # finding on the Classic Controller data format rules.
    add_executable(rtslot_wpad_tests tests/rtslot_wpad_tests.cpp runtime/rtslot.c)
    target_include_directories(rtslot_wpad_tests PRIVATE runtime)
    target_compile_options(rtslot_wpad_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME rtslot_wpad COMMAND rtslot_wpad_tests)
    # Sources (runtime/rtsrc.h): each player's controller, one sample a report.
    add_executable(rtsrc_tests tests/rtsrc_tests.cpp runtime/rtsrc.c runtime/rthome.c)
    target_include_directories(rtsrc_tests PRIVATE runtime)
    target_compile_definitions(rtsrc_tests PRIVATE RT_PAD_STANDIN)
    target_compile_options(rtsrc_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME rtsrc COMMAND rtsrc_tests)
    # A real Classic Controller as a source (#658, runtime/rtsrc.h).
    add_executable(rtsrc_classic_tests tests/rtsrc_classic_tests.cpp runtime/rtsrc.c runtime/rthome.c)
    target_include_directories(rtsrc_classic_tests PRIVATE runtime)
    target_compile_definitions(rtsrc_classic_tests PRIVATE RT_PAD_STANDIN RT_PAD_FORM_GAMECUBE)
    target_compile_options(rtsrc_classic_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME rtsrc_classic COMMAND rtsrc_classic_tests)
    # Delivery (runtime/rtdeliver.h): the words and the raw report.
    add_executable(rtdeliver_tests tests/rtdeliver_tests.cpp runtime/rtdeliver.c runtime/rtshape.c runtime/rtsrc.c runtime/rthome.c)
    target_include_directories(rtdeliver_tests PRIVATE runtime)
    target_compile_definitions(rtdeliver_tests PRIVATE RT_PAD_STANDIN)
    target_compile_options(rtdeliver_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME rtdeliver COMMAND rtdeliver_tests)
    add_executable(gcwii_pointing_tests tests/gcwii_pointing_tests.cpp runtime/rtgcwii.c runtime/rtslot.c runtime/rtsrc.c runtime/rtshape.c runtime/rtdeliver.c runtime/rthome.c)
    target_include_directories(gcwii_pointing_tests PRIVATE runtime)
    target_compile_definitions(gcwii_pointing_tests PRIVATE RT_PAD_STANDIN RT_PAD_FORM_POINTING)
    target_compile_options(gcwii_pointing_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME gcwii_pointing COMMAND gcwii_pointing_tests)
    # The adapter-only pad blob's driver (runtime/pad, wiiu#45): the
    # adapter's tests again, against rtgcad.c built without the other USB
    # pads' code. Its own copy of rtgcad.c takes the library's place.
    add_executable(gcad_adapteronly_tests tests/gcad_tests.cpp runtime/rtgcad.c)
    target_compile_definitions(gcad_adapteronly_tests PRIVATE GCAD_ADAPTER_ONLY)
    target_link_libraries(gcad_adapteronly_tests PRIVATE riftwii)
    target_compile_options(gcad_adapteronly_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME gcad_adapteronly COMMAND gcad_adapteronly_tests)
    add_executable(packcatalog_tests tests/packcatalog_tests.cpp wii/menu/packcatalog.cpp)
    target_include_directories(packcatalog_tests PRIVATE wii/menu wii/core wii/launch wii/storage wii/online)
    target_link_libraries(packcatalog_tests PRIVATE riftwii)
    target_compile_options(packcatalog_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME packcatalog COMMAND packcatalog_tests)
    # The installer's temporary NAND access must be restored on every exit.
    add_executable(installer_cios_tests tests/installer_cios_tests.cpp channel/installer/cios.cpp)
    target_include_directories(installer_cios_tests PRIVATE tests/installer_mock channel/installer)
    target_link_libraries(installer_cios_tests PRIVATE riftwii)
    target_compile_options(installer_cios_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME installer_cios COMMAND installer_cios_tests)
    set_tests_properties(installer_cios PROPERTIES SKIP_RETURN_CODE 77)
    # System Menu resources through ES, with a small mock of its read calls.
    add_executable(wiimenucontent_tests tests/wiimenucontent_tests.cpp wii/menu/wiimenucontent.cpp)
    target_include_directories(wiimenucontent_tests PRIVATE tests/wii_mock wii/menu wii/core wii/launch)
    target_link_libraries(wiimenucontent_tests PRIVATE riftwii)
    target_compile_options(wiimenucontent_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME wiimenucontent COMMAND wiimenucontent_tests)
    # The same contents from their NAND files, when ES refuses them.
    add_executable(wiimenunand_tests tests/wiimenunand_tests.cpp wii/menu/wiimenunand.cpp)
    target_include_directories(wiimenunand_tests PRIVATE
        tests/movedchannels_mock tests/wii_mock wii/menu wii/core wii/launch)
    target_link_libraries(wiimenunand_tests PRIVATE riftwii)
    target_compile_options(wiimenunand_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME wiimenunand COMMAND wiimenunand_tests)
    # Return-to is sent before a title runs and kept until IOS reloads.
    add_executable(d2xreturnto_tests tests/d2xreturnto_tests.cpp wii/launch/d2xreturnto.cpp)
    target_include_directories(d2xreturnto_tests PRIVATE tests/wii_mock wii/launch wii/storage wii/core runtime)
    target_link_libraries(d2xreturnto_tests PRIVATE riftwii)
    target_compile_options(d2xreturnto_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME d2xreturnto COMMAND d2xreturnto_tests)
    # Channel ticket retries and the copied-NAND system launch, against ES.
    add_executable(channelidentity_tests tests/channelidentity_tests.cpp wii/launch/channelidentity.cpp)
    target_include_directories(channelidentity_tests PRIVATE tests/wii_mock wii/launch wii/core)
    target_link_libraries(channelidentity_tests PRIVATE riftwii)
    target_compile_options(channelidentity_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME channelidentity COMMAND channelidentity_tests)
    # The Wii DI client itself, against a mocked IOS (tests/wii_mock).
    add_executable(d2xreload_tests tests/d2xreload_tests.cpp wii/launch/di.cpp wii/core/mem1tail.c)
    target_include_directories(d2xreload_tests PRIVATE tests/wii_mock wii wii/core wii/menu wii/launch wii/hooks wii/controllers wii/storage wii/online)
    target_link_libraries(d2xreload_tests PRIVATE riftwii)
    target_compile_options(d2xreload_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME d2xreload COMMAND d2xreload_tests)
    add_executable(disccache_io_tests tests/disccache_io_tests.cpp wii/launch/di.cpp wii/core/mem1tail.c)
    target_include_directories(disccache_io_tests PRIVATE tests/wii_mock wii/launch wii/core)
    target_link_libraries(disccache_io_tests PRIVATE riftwii)
    target_compile_options(disccache_io_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME disccache_io COMMAND disccache_io_tests)
    # The USB keyboard's thread stopped and started while its read waits,
    # against mocked libogc threads and libwiikeyboard.
    add_executable(usbkeyboard_tests tests/usbkeyboard_tests.cpp wii/controllers/usbkeyboard.cpp)
    target_include_directories(usbkeyboard_tests PRIVATE tests/usbkeyboard_mock tests/wii_mock wii/controllers)
    find_package(Threads REQUIRED)
    target_link_libraries(usbkeyboard_tests PRIVATE Threads::Threads)
    target_compile_options(usbkeyboard_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME usbkeyboard COMMAND usbkeyboard_tests)
    # The production picture worker against real card files and counted
    # HTTP calls. Separate processes prove caches survive a restart.
    add_executable(emulatorcovers_io_tests tests/emulatorcovers_io_tests.cpp
        wii/menu/emulatorcovers.cpp wii/menu/emupicture.cpp wii/core/textfile.cpp)
    target_include_directories(emulatorcovers_io_tests PRIVATE
        tests/movedchannels_mock tests/wii_mock wii/menu wii/core wii/storage
        wii/launch wii/online runtime runtime/resident)
    target_link_libraries(emulatorcovers_io_tests PRIVATE riftwii)
    target_compile_options(emulatorcovers_io_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/emulatorcovers-card")
    foreach(mode prepare restart)
        add_test(NAME emulatorcovers_${mode} COMMAND emulatorcovers_io_tests ${mode})
        set_tests_properties(emulatorcovers_${mode} PROPERTIES
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/emulatorcovers-card")
    endforeach()
    set_tests_properties(emulatorcovers_prepare PROPERTIES FIXTURES_SETUP emulatorcovers_card)
    set_tests_properties(emulatorcovers_restart PROPERTIES FIXTURES_REQUIRED emulatorcovers_card)
    # The Ogg player's thread against a pretend mixer and decoder (#939): a
    # song's end, pauses near it, and a looping song.
    add_executable(oggplayer_tests tests/oggplayer_tests.cpp vendor-libgui/source/oggplayer.c)
    target_include_directories(oggplayer_tests PRIVATE tests/ogg_mock vendor-libgui/source)
    # The third-party player casts its file callbacks to Tremor's types.
    target_compile_options(oggplayer_tests PRIVATE -Wall -Wextra -Werror -Wno-cast-function-type)
    add_test(NAME oggplayer COMMAND oggplayer_tests)
    # The menu's video code after a launch reset the graphics chip (#951).
    # libwiigui's input.h and gui.h are left out by their own include guards.
    add_executable(menuvideo_tests tests/menuvideo_tests.cpp vendor-libgui/source/video.cpp)
    target_include_directories(menuvideo_tests PRIVATE tests/menuvideo_mock vendor-libgui/source wii/core)
    target_compile_definitions(menuvideo_tests PRIVATE _INPUT_H_ LIBWIIGUI_H)
    # libwiigui's own code has a variable it never uses.
    target_compile_options(menuvideo_tests PRIVATE -Wall -Wextra -Werror -Wno-unused-variable)
    add_test(NAME menuvideo COMMAND menuvideo_tests)
    # The loading/copying light, including timer failures and shutdown.
    add_executable(disclight_tests tests/disclight_tests.cpp wii/core/disclight.cpp)
    target_include_directories(disclight_tests PRIVATE tests/disclight_mock wii/core)
    target_link_libraries(disclight_tests PRIVATE riftwii)
    target_compile_options(disclight_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    foreach(mode normal create-failure schedule-failure)
        add_test(NAME disclight_${mode} COMMAND disclight_tests ${mode})
    endforeach()
    add_executable(sdio_tests tests/sdio_tests.cpp wii/storage/sdio.cpp)
    target_include_directories(sdio_tests PRIVATE tests/wii_mock wii/storage)
    target_compile_options(sdio_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME sdio COMMAND sdio_tests)
    # d2x's SD device across IOS reloads (#270), against a mocked IOS.
    add_executable(d2xsd_tests tests/d2xsd_tests.cpp wii/storage/d2xsd.cpp wii/core/mem1tail.c)
    target_include_directories(d2xsd_tests PRIVATE tests/wii_mock wii/storage wii/core runtime)
    target_compile_options(d2xsd_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME d2xsd COMMAND d2xsd_tests)
    # d2x's NAND emulation from the SD card (#128): the card let go before
    # d2x's FAT module mounts it, against a mocked IOS and libfat.
    add_executable(d2xnandemu_tests tests/d2xnandemu_tests.cpp wii/storage/d2xnandemu.cpp)
    target_include_directories(d2xnandemu_tests PRIVATE tests/wii_mock wii/storage wii/core)
    target_link_libraries(d2xnandemu_tests PRIVATE riftwii)
    target_compile_options(d2xnandemu_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME d2xnandemu COMMAND d2xnandemu_tests)
    # The launch's own /dev/usb/hid handle across IOS reloads (#284), against a mocked IOS.
    add_executable(hidsession_tests tests/hidsession_tests.cpp wii/hooks/hidsession.cpp)
    target_include_directories(hidsession_tests PRIVATE tests/wii_mock wii/hooks runtime)
    target_compile_options(hidsession_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME hidsession COMMAND hidsession_tests)
    # Connected mappings must get slots before absent pads fill the catalog,
    # including launches without a menu scan and with the adapter setting off.
    add_executable(hidpads_tests tests/hidpads_tests.cpp wii/controllers/hidpads.cpp wii/hooks/wpadsettings.cpp)
    target_include_directories(hidpads_tests PRIVATE tests/hidpads_mock tests/movedchannels_mock wii/controllers wii/core wii/hooks)
    target_link_libraries(hidpads_tests PRIVATE riftwii)
    target_compile_options(hidpads_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    foreach(mode connected initialize absent unmapped adapter xbox logitech mic switchpro off)
        add_test(NAME hidpads_${mode} COMMAND hidpads_tests ${mode}
            "${CMAKE_CURRENT_BINARY_DIR}/hidpads-test-${mode}")
    endforeach()
    foreach(suite logtext nandwrite gclan hardwareaccess meet roomlist menuheap usbscan usbdrive timetext mem2ledger playerorder dlcfiles netshare ctgprsave dnsquery applist appcatalog httpchunk foldernames homelist imagecache vsdbuildcache disccache patch overlay apply expand mempatch launch compat fst disc redirect fat32 ntfs titles canvas usbgame wbfspart wfs wfstitle rtfat rtfs dol hook riifs extras gcad hidconfig hidimport builtinpads png shot rvz codebuild qrcode report gamefault rtfaultstack vsd vsdblob gxpatches ctgpconfig ctgparena ctgpapply ctgpefa ctgpfat ctgpfields ctgpfiles ctgpdsa ctgphash ctgpimage ctgplaunch ctgpmmu ctgppackages ctgpsign ctgptables ctgpupdate ctgphashupdate ctgpchain ctgppackwrite ctgppending timeleft ctgpjournal ctgpcheck ctgphashlookup ctgpstage2 ctgpyaz0 theme riitag sysfont brfnt vsdparts vsdbuild modart bnr bnrsound themepack d2xversion nandcheck offlinegames casecolour extrasbudget wpadlog gametdb pro vcdiff gcoverlay gccard gccrash gclayout gcload gcclock gcbanner gcrvz gcports gccontrols sharednand emunand nandchannel channelchecks wadfile contentbin homeorder homeinput profiles namekeys gcvideo gcfont gcreset gcprograms gctgc gcexi gctri gcvolume gcaram stash plugin gcrequest gcmempatch gcexecpacks gcgcad gcdsp gcreal osrestart rtrestart textlines appmeta homebrewmatch themebrowse gcdisc ghcheats menufont cardvolume returnstub padleave channelupdate sdhotplug sdwrite wiisound nandlist ratingmark parental musiclist menumotion streamformat emulatorfile emulatorart emulatorbanner picturepick wiiflowplugin codemods modcover homechord discdump gamepage rtzstd vsdra gcstorage padcal hbmsearch padhome miidb codescan gcwii padnative rtnet rtaes padplace codeledger classicroute padfeatures priiloaderboot padseg sdhcdriver netlobby netcrypt netplayconfig padlayout)
        add_executable(${suite}_tests tests/${suite}_tests.cpp)
        target_link_libraries(${suite}_tests PRIVATE riftwii)
        if(suite STREQUAL "netcrypt")
            target_include_directories(netcrypt_tests PRIVATE runtime runtime/gc vendor-bearssl/inc vendor-bearssl/src
                plugins/netplay plugins/common)
            target_sources(netcrypt_tests PRIVATE runtime/netcrypt.c runtime/gc/gc_netplay.c src/net/netkeys.cpp
                plugins/netplay/session.cpp
                vendor-bearssl/src/symcipher/chacha20_ct.c vendor-bearssl/src/symcipher/poly1305_ctmul32.c
                vendor-bearssl/src/ec/ec_c25519_m31.c vendor-bearssl/src/mac/hmac.c vendor-bearssl/src/codec/ccopy.c
                vendor-bearssl/src/hash/sha2small.c vendor-bearssl/src/codec/dec32be.c vendor-bearssl/src/codec/enc32be.c)
            # BearSSL's x86 shortcut (a 4-byte read at any address) is undefined
            # behaviour to the sanitizers: its byte-by-byte code runs here.
            target_compile_definitions(netcrypt_tests PRIVATE BR_LE_UNALIGNED=0 BR_BE_UNALIGNED=0)
        endif()
        if(suite STREQUAL "netplayconfig")
            target_include_directories(${suite}_tests PRIVATE runtime)
        endif()
        if(suite STREQUAL "redirect")
            target_sources(${suite}_tests PRIVATE tests/redirect_legacy.c)
        endif()
        if(suite STREQUAL "vsd")
            target_sources(${suite}_tests PRIVATE tests/vsd_legacy.c)
        endif()
        if(suite STREQUAL "ctgpstage2" OR suite STREQUAL "appcatalog")
            target_link_libraries(${suite}_tests PRIVATE ZLIB::ZLIB)
        endif()
        target_compile_options(${suite}_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        if(suite STREQUAL "gcload" OR suite STREQUAL "gccrash" OR suite STREQUAL "gcrvz" OR suite STREQUAL "gcports" OR suite STREQUAL "gccontrols" OR suite STREQUAL "gcvideo" OR suite STREQUAL "gcgcad" OR suite STREQUAL "gcexi" OR suite STREQUAL "gctri" OR suite STREQUAL "gcvolume" OR suite STREQUAL "gctgc" OR suite STREQUAL "gcdisc" OR suite STREQUAL "gcprograms" OR suite STREQUAL "gcstorage")
            target_include_directories(${suite}_tests PRIVATE runtime/gc)
        endif()
        # The adapter's ports in a GameCube game: its port-filling half
        # (the rest talks to IOS and is built for the Wii only).
        if(suite STREQUAL "gcgcad")
            target_sources(${suite}_tests PRIVATE runtime/gc/gc_gcad.c)
        endif()
        if(suite STREQUAL "hidimport")
            # Exercise the Wii file reader with a mock USB volume as well.
            target_sources(${suite}_tests PRIVATE wii/controllers/nintendontimport.cpp)
            target_include_directories(${suite}_tests PRIVATE wii/controllers wii/storage wii/launch)
        endif()
        # The Triforce boards' platform-free half (runtime/gc/gc_tri.c).
        if(suite STREQUAL "gctri")
            target_sources(${suite}_tests PRIVATE runtime/gc/gc_tri.c)
        endif()
        if(suite STREQUAL "rtzstd")
            # RiftWii's in-game decoder against the vendored reference one.
            target_sources(${suite}_tests PRIVATE tests/rtzstd_probe.c)
            target_include_directories(${suite}_tests PRIVATE runtime vendor-zstd)
            target_link_libraries(${suite}_tests PRIVATE zstddec)
            add_test(NAME ${suite} COMMAND ${suite}_tests "${CMAKE_SOURCE_DIR}/tests/fixtures")
        elseif(suite STREQUAL "rvz")
            # The parts of tests/rvz_tests.cpp, so that its minute of work
            # is spread over the processor's cores.
            add_test(NAME rvz COMMAND rvz_tests "${CMAKE_SOURCE_DIR}/tests/fixtures" local)
            foreach(part smb2 smb2_iso smb2_wbfs nfs4 nfs4_iso nfs4_wbfs)
                add_test(NAME rvz_${part} COMMAND rvz_tests "${CMAKE_SOURCE_DIR}/tests/fixtures" ${part})
                set_tests_properties(rvz_${part} PROPERTIES SKIP_RETURN_CODE 77)
            endforeach()
        elseif(suite STREQUAL "compat" OR suite STREQUAL "vcdiff" OR suite STREQUAL "stash" OR suite STREQUAL "plugin")
            add_test(NAME ${suite} COMMAND ${suite}_tests "${CMAKE_SOURCE_DIR}/tests/fixtures")
        elseif(suite STREQUAL "vsd")
            add_test(NAME ${suite} COMMAND ${suite}_tests)
            add_test(NAME vsd_entries COMMAND ${suite}_tests "${CMAKE_SOURCE_DIR}/build-runtime/riftwii_vsd.bin")
            set_tests_properties(vsd_entries PROPERTIES SKIP_RETURN_CODE 77)
        elseif(suite STREQUAL "menufont" OR suite STREQUAL "gccrash" OR suite STREQUAL "ratingmark" OR suite STREQUAL "codebuild")
            # The committed fonts/translations, the GameCube flag definitions,
            # the rating marks and the Gecko code handlers (vendor-gecko).
            add_test(NAME ${suite} COMMAND ${suite}_tests "${CMAKE_SOURCE_DIR}")
        else()
            add_test(NAME ${suite} COMMAND ${suite}_tests)
        endif()
        # A suite that cannot run here (no memory at the Wii's addresses)
        # exits 77: shown as skipped, not passed.
        set_tests_properties(${suite} PROPERTIES SKIP_RETURN_CODE 77)
    endforeach()
    target_sources(apply_tests PRIVATE tests/patch_files.cpp)
    target_sources(expand_tests PRIVATE tests/patch_files.cpp)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/hidimport-test")
    set_tests_properties(hidimport PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/hidimport-test")
    # Keep the pre-rewrite engine as a host-only differential oracle. Both
    # executables use the same scenarios and emit address-free I/O transcripts.
    add_library(fs_reference STATIC tests/reference/rtfat.c tests/reference/rtfs.c)
    target_include_directories(fs_reference PUBLIC tests/reference)
    set_target_properties(fs_reference PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    foreach(suite rtfat rtfs)
        add_executable(${suite}_reference_tests tests/${suite}_tests.cpp)
        target_compile_definitions(${suite}_reference_tests PRIVATE RTFAT_REFERENCE)
        target_include_directories(${suite}_reference_tests BEFORE PRIVATE tests/reference)
        target_link_libraries(${suite}_reference_tests PRIVATE fs_reference riftwii)
        target_compile_options(${suite}_reference_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME ${suite}_differential COMMAND "${CMAKE_COMMAND}"
            "-Dreference=$<TARGET_FILE:${suite}_reference_tests>"
            "-Dcurrent=$<TARGET_FILE:${suite}_tests>"
            "-Dtrace=${CMAKE_CURRENT_BINARY_DIR}/${suite}-trace"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/fs_differential.cmake")
        # Where the engines cannot run (their suites exit 77), the script
        # says so and the comparison is shown as skipped, not failed.
        set_tests_properties(${suite}_differential PROPERTIES
            SKIP_REGULAR_EXPRESSION "skipped: (reference|current) cannot run on this host")
    endforeach()
    # The far copy that starts a DOL landing on the running program.
    add_executable(channel_farcopy_tests tests/channel_farcopy_tests.c)
    target_include_directories(channel_farcopy_tests PRIVATE tests/channel_mock)
    target_compile_options(channel_farcopy_tests PRIVATE -Wall -Wextra -Werror
        -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast)
    add_test(NAME channel_farcopy COMMAND channel_farcopy_tests "${CMAKE_SOURCE_DIR}/tests/fixtures")
    # The boot loader has its own validator; common/dolboot.c is tested above.
    add_executable(channel_loader_entry_tests tests/channel_loader_entry_tests.c)
    target_compile_options(channel_loader_entry_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME channel_loader_entry COMMAND channel_loader_entry_tests)
endif()
