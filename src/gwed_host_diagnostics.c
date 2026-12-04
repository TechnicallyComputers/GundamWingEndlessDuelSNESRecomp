/* Title recorder adapter; timing and window ownership remain in the engine. */
#include "desktop/host_main.h"
#include "diagnostics_mod.h"
#include <string.h>
static double wall[SNES_HOST_INPUT+1],cpu[SNES_HOST_INPUT+1],wanted=-1,last_present;
static unsigned seen,cpu_seen;
static double value(unsigned p) {return seen&(1u<<p)?wall[p]:-1;}
static double cpu_value(unsigned p) {return cpu_seen&(1u<<p)?cpu[p]:-1;}
void GwedHostObserve(const SnesHostObservation *o) {
  if(o->kind==SNES_HOST_SESSION) {GwedDiag_NoteVideo(o->window,o->renderer,o->vsync);return;}
  if(o->event && o->wanted_seconds<0)GwedDiag_NoteEvent(o->event);
  if(o->kind==SNES_HOST_EVENT && o->phase==SNES_HOST_WAIT) {wanted=o->wanted_seconds*1000;return;}
  if(o->kind==SNES_HOST_PHASE && o->phase<=SNES_HOST_INPUT) {
    wall[o->phase]+=o->seconds*1000;seen|=1u<<o->phase;
    if(o->thread_cpu_seconds>=0) {cpu[o->phase]+=o->thread_cpu_seconds*1000;cpu_seen|=1u<<o->phase;}
    if(o->phase==SNES_HOST_PRESENT) {
      if(last_present)GwedDiag_NotePresentIntervalMs((o->at-last_present)*1000);
      last_present=o->at;
    }
  }
  if(o->kind!=SNES_HOST_ITERATION && o->kind!=SNES_HOST_END)return;
  GwedDiag_NotePresentMs(value(SNES_HOST_PRESENT));
  GwedDiag_NotePresentPhases(value(SNES_HOST_ACQUIRE),value(SNES_HOST_CLEAR),value(SNES_HOST_BLIT),-1,-1,value(SNES_HOST_SWAP));
  double guest=value(SNES_HOST_GUEST),raster=value(SNES_HOST_RASTER);
  GwedDiag_NoteLoopPhases(guest<0?raster:guest+(raster>0?raster:0),value(SNES_HOST_EVENTS),value(SNES_HOST_WAIT));
  GwedDiag_NoteEmulateCpuMs(cpu_value(SNES_HOST_GUEST));
  GwedDiag_NoteUploadCpuMs(cpu_value(SNES_HOST_ACQUIRE));
  GwedDiag_NoteTextureLockMs(value(SNES_HOST_TEXTURE_LOCK));
  GwedDiag_NoteTextureFillUnlockMs(value(SNES_HOST_COMPOSE),value(SNES_HOST_TEXTURE_UNLOCK));
  GwedDiag_NoteIterationMs(o->seconds*1000,o->thread_cpu_seconds<0?-1:o->thread_cpu_seconds*1000);
  GwedDiag_NotePaceMs(wanted,value(SNES_HOST_WAIT));
  GwedDiag_NoteInputHeadMs(value(SNES_HOST_INPUT));
  if(o->refresh_hz>0 && o->seconds>2/o->refresh_hz)
    GwedDiag_NoteLongIteration(o->seconds*1000,o->thread_cpu_seconds<0?-1:o->thread_cpu_seconds*1000);
  memset(wall,0,sizeof(wall));memset(cpu,0,sizeof(cpu));seen=cpu_seen=0;wanted=-1;
}
