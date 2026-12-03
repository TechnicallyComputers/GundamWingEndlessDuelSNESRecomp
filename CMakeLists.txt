cmake_minimum_required(VERSION 3.20)
project(GundamWingEndlessDuelSNESRecomp LANGUAGES C CXX)
set(SNESRECOMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/snesrecomp" CACHE PATH "Engine checkout")
set(RECOMP_UI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/recomp-ui" CACHE PATH "Shared UI checkout")
include("${SNESRECOMP_ROOT}/cmake/SnesGame.cmake")
snesrecomp_add_game(GundamWingEndlessDuelSNESRecomp TIER2
    SOURCES src/main.c src/game_rtl.c src/gwed_display.c src/gwed_ws_patch.c
        src/gwed_host_policy.c src/translation_mod.c src/widescreen_mod.c
        src/flashguard_mod.c src/diagnostics_mod.c src/gen_stubs.c
    IDENTITY_SOURCES src/game_rtl.c src/diagnostics_mod.c src/gwed_host_policy.c)
