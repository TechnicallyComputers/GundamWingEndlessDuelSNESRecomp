/* Gundam title identity, display policy and accessibility hook. */
#include "desktop/host_main.h"
#include "desktop/config.h"
#include "snesrecomp_rom_identity.h"
#include "snes/ppu.h"
#include "snes/snes.h"
#include "game_rtl.h"
#include "gwed_display.h"
#include "diagnostics_mod.h"
#include "flashguard_mod.h"
#include "recomp_flash_guard.h"
#include <string.h>
#include <stdio.h>
struct SnesHostLobbyOpts;
const struct SnesHostLobbyOpts *GwedLobbyOptions(void);
int GwedPrepareNetplay(int, char *, size_t);
int GwedNetplayReady(char *, size_t);
void GwedMachineReady(void);
void GwedSessionEnded(void);
void GwedModsInitialized(void);
static bool s_integer_scale;
static RecompFlashGuard *s_guard;
static bool s_guard_failed;
static const SnesConfigBinding bindings[] = {
  {"Video","Aspect",SNES_CONFIG_U8,&g_config.display_aspect},
  {"Video","IgnoreAspect",SNES_CONFIG_BOOL,&g_config.ignore_aspect_ratio},
  {"Video","IntegerScale",SNES_CONFIG_BOOL,&s_integer_scale},
  {"Video","LinearFilter",SNES_CONFIG_BOOL,&g_config.linear_filtering},
  {"Video","Fullscreen",SNES_CONFIG_U8,&g_config.fullscreen},
};
static void prepare(int dw,int dh,int *width,int *height) {
  GwedDisplay_UpdateWindow(dw,dh);
  *width=GwedDisplay_GetCurrentFrameWidth(); *height=224;
}
static void viewport(int w,int h,int dw,int dh,SnesDisplayViewport *out) {
  GwedDisplay_SetPresentation(g_config.display_aspect,g_config.ignore_aspect_ratio,s_integer_scale);
  GwedDisplay_ComputeViewport(w,h,dw,dh,out);
}
static int base_width(int width) {
  (void)width;GwedDisplay_ConfigureSelection();
  return GwedDisplay_GetWindowBaseWidth(GwedDisplay_ComputeFrameWidth(GwedDisplay_IsWidescreenSelected()),224);
}
static int present(const uint8_t *field,int w,int h,int dw,int dh,SnesDesktopPresentSurface *out) {
  GwedDisplay_UpdateWindow(dw,dh);
  if (!GwedFlashGuard_Limit()) return 0;
  static uint32_t pixels[kPpuMaxFrameWidth*240];
  if (!s_guard && !s_guard_failed) {
    s_guard=recomp_flash_guard_create();
    if(!s_guard) {s_guard_failed=true;fprintf(stderr,"Flash reduction unavailable; using the original frame.\n");}
  }
  if(!s_guard)return 0;
  memcpy(pixels,field,(size_t)w*h*4);
  recomp_flash_guard_set_limit(s_guard,GwedFlashGuard_Limit());
  recomp_flash_guard_apply(s_guard,pixels,w,h,(size_t)w*4);
  *out=(SnesDesktopPresentSurface){.pixels=pixels,.pitch=(size_t)w*4,.width=w,.height=h};
  return 1;
}
static void reset(void) { if(s_guard) recomp_flash_guard_reset(s_guard); }
static void stop(void) {
  if(s_guard) recomp_flash_guard_destroy(s_guard);
  s_guard=NULL; GwedSessionEnded();
}
int main(int argc,char **argv) {
  ConfigSetBindings(bindings,sizeof(bindings)/sizeof(bindings[0]));
  const SnesDesktopHostGame game={
    .default_config_ini="[Graphics]\nWindowScale = 3\nFrameBlend = 1\nVSync = 0\n",
    .mods_initialized=GwedModsInitialized,
    .lobby_rom_fingerprint=1,
    .display_name="Gundam Wing Endless Duel", .window_title="Gundam Wing Endless Duel",
    .launcher_title="Gundam Wing Endless Duel", .region="Japan",
    .rom_file=SNESRECOMP_ROM_FILE, .expected_sha256_hex=SNESRECOMP_ROM_EXPECTED_SHA256,
    .expected_crc32_hex=SNESRECOMP_ROM_EXPECTED_CRC32, .game_id=SNESRECOMP_ROM_GAME_ID,
    .build_version=SNESRECOMP_BUILD_VERSION, .game_info=&kGameInfo, .num_players=2,
    .debug_port=4370, .env_prefix="GWED", .sram_path="saves/gwed.srm",
    .native_widescreen=1, .display_aspect_supported=1, .shader_supported=1,
    .state_menu_hotkeys=1, .rewind_settings=1, .in_game_launcher=1,
    .on_machine_ready=GwedMachineReady, .on_reset=reset, .on_shutdown=stop,
    .prepare_frame=prepare, .compute_viewport=viewport, .present_frame=present,
    .window_base_width=base_width,
    .host_observation_enabled=GwedDiag_Active,.host_observation=GwedHostObserve,
#if defined(SNES_HAS_LOBBY_CLIENT)
    .lobby_options=GwedLobbyOptions, .prepare_netplay=GwedPrepareNetplay, .netplay_ready=GwedNetplayReady,
#endif
  };
  return snesrecomp_desktop_main(&game,argc,argv);
}
