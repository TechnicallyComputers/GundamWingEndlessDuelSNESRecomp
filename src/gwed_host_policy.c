/* Title rules; lobby/session lifecycle is owned by the engine. */
#include "desktop/host_main.h"
#include "desktop/config.h"
#include "gwed_display.h"
#include "gwed_ws_patch.h"
#include "snes/ppu.h"
#include "widescreen.h"
#include "flashguard_mod.h"
#include "mod_runtime.h"
#include "snes_text_xlate.h"
#if defined(SNES_HAS_LOBBY_CLIENT)
#include "netplay/snes_host_lobby.h"
#include "netplay/snes_host_app.h"
#include "netplay/snes_netplay_rb.h"
#endif
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static int s_netplay, s_peer_margin = -1;
/* One match rule for automatch, hosted rooms and direct sessions. Offline
 * aspect choices remain local; an online wide field has 43-pixel margins. */
static int GwedNetworkMargin(void) { return GwedDisplay_IsWidescreenSelected() ? 43 : 0; }
#if defined(SNES_HAS_LOBBY_CLIENT)
static void GwedFillMatchCaps(void *ctx, const void *settings_v,
                              SnesLobbyMatchCaps *out)
{
    int ws_extra;
    GwedDisplay_ConfigureSelection();
    (void)ctx;
    /* `settings_v` is recomp-ui's RecompLauncherCSettings. MetalWarriors
     * reads settings->ignore_aspect out of it; this title cannot, because
     * recomp-ui does not draw the ignore-aspect / integer-scale controls for
     * SNES and gi.widescreen_supported is 0 here, so that field is never
     * anything but its default. config.ini [Video] IgnoreAspect is this
     * game's real authority (see GwedDisplay_SetPresentation, which is
     * configured from the same key AFTER this callback has already run), and
     * reading the ini directly also keeps this callback free of the
     * RECOMP_LAUNCHER-only header. */
    (void)settings_v;
    if (!out)
        return;
    /* The width is pinned per session (GwedDisplay_BeginSession); before the
     * first session it is 256, so derive from what the Mods package asked for
     * and the same SNESRECOMP_WS_EXTRA override the session will use. That
     * makes the room's published caps and the booted session agree.
     *
     * "Asked for" is the mod runtime's SELECTION, not
     * GwedDisplay_IsWidescreenEnabled: that flag is set by the plugin
     * activation pass, which runs after SnesInit, i.e. after this callback has
     * already published. Reading it here reported ws_extra=0 from every fresh
     * launch with the package on, so the guest saw "ours 43, negotiated 0",
     * both peers kept native sprite bounds, and fighters vanished at the 4:3
     * edge of a wide frame (game_log: "[ws-patch] netplay caps disagree"). */
    ws_extra = GwedNetworkMargin();
    out->valid = 1;
    out->widescreen = ws_extra > 0;
    /* The HUD anchoring rides the same presentation policy as the margins;
     * there is no separate switch for it in this title. */
    out->widescreen_hud = ws_extra > 0;
    out->ignore_aspect = g_config.ignore_aspect_ratio != 0;
    out->ws_extra = ws_extra;
    fprintf(stderr, "netplay: publishing match caps widescreen=%d hud=%d "
                    "ws_extra=%d ignore_aspect=%d\n",
            out->widescreen, out->widescreen_hud, out->ws_extra,
            out->ignore_aspect);
}

/*
 * mods_enabled for an automatch ticket: is a SIM-AFFECTING feature on locally
 * BEYOND what this ruleset imposes?
 *
 * Two of this title's three packages touch the sim:
 *
 *   - widescreen, because the P8 sprite-bounds patch writes the cart's ROM
 *     image (gwed_ws_patch.c). The wide backgrounds and HUD are presentation
 *     and digest-safe; that one patch is not.
 *   - localization, because it patches ROM text.
 *
 * Widescreen is EXCUSED when the chosen ruleset itself pins a margin: the
 * server is then instructing both peers to run that patched sim, so it is the
 * ruleset rather than a divergence. Answering 1 for it would make a widescreen
 * queue permanently unusable by the very feature it exists to standardize.
 * A margin the ruleset does NOT ask for is still a divergence, so the check is
 * ws_extra > 0 and not merely "the ruleset mentions widescreen".
 *
 * Localization is never excused: v1 rulesets carry no mod plan, so there is no
 * way for a ruleset to impose a language, and two peers with different text
 * patches are running different ROM images.
 */
/*
 * The SIM-AFFECTING part of this build's effective mod set, in the mod
 * runtime's own canonical form.
 *
 * snes_mod_runtime_effective_set_c emits one line per ENABLED feature, sorted,
 * with resolved option values -- built precisely so two peers can compare
 * selections byte for byte. But it lists EVERY enabled feature, and not every
 * feature is simulation state: perf_log writes a log file and touches no guest
 * memory, so requiring a queue's members to agree about it would refuse
 * matches over a diagnostic.
 *
 * Which of a game's features touch the sim is knowledge only that game has, so
 * the filter is here rather than in the runtime. This title has exactly two:
 *
 *   - gwed.enhancement.widescreen -- the P8 sprite-bounds patch writes the
 *     cart's ROM image (gwed_ws_patch.c). The wide backgrounds and HUD are
 *     presentation; that patch is not.
 *   - gwed.localization -- snes_text_xlate applies ram_patches every frame, so
 *     the translation is guest memory, not an overlay on top of it.
 *
 * A feature added later and left out of this list is a silent desync, which is
 * why the default is to INCLUDE an unknown package rather than skip it: a new
 * package blocks queueing until somebody decides it is safe, instead of
 * pairing players who do not match.
 */
/* Compare two canonical mod sets. Both are already sorted, resolved text, so
 * this is string equality -- with "" and "(none)" treated as the same empty
 * set, because the runtime writes the latter and a ruleset that simply omits
 * mod_set gives the former. */
static int gwed_mod_set_equal(const char *a, const char *b)
{
    const char *ea = (!a || !a[0] || !strncmp(a, "(none)", 6)) ? "" : a;
    const char *eb = (!b || !b[0] || !strncmp(b, "(none)", 6)) ? "" : b;
    return strcmp(ea, eb) == 0;
}

/* Which package the two sets disagree about, in words a player can act on.
 * Reports the FIRST difference rather than all of them: a queue mismatch is
 * fixed one toggle at a time, and the next attempt names the next one. */
/* Copy the `package@version/feature` head of a canonical mod-set line.
 *
 * Option values are dropped. They are part of what the sets compare, but they
 * are not what a player acts on: naming a whole line at them ends "...
 * flash_guard strength=standard is not on this queue's approved list", where
 * the strength had nothing to do with the refusal. */
static void gwed_mod_line_copy(const char *line, char *out, size_t cap)
{
    const char *nl = strchr(line, '\n');
    const char *sp = strchr(line, ' ');
    size_t len = nl ? (size_t)(nl - line) : strlen(line);
    if (sp && (!nl || sp < nl)) len = (size_t)(sp - line);
    if (len >= cap) len = cap - 1;
    memcpy(out, line, len);
    out[len] = '\0';
}

/* Is `line`'s package (everything up to the '@') present anywhere in `set`? */
static int gwed_mod_set_has_package(const char *set, const char *line)
{
    char prefix[160];
    const char *at = strchr(line, '@');
    size_t len;
    if (!set || !at) return 0;
    len = (size_t)(at - line) + 1;          /* keep the '@' so a prefix of a
                                             * longer id cannot match */
    if (len >= sizeof(prefix)) return 0;
    memcpy(prefix, line, len);
    prefix[len] = '\0';
    return strstr(set, prefix) != NULL;
}

/*
 * Which package the two sets disagree about, in words a player can act on.
 *
 * Reports the FIRST difference rather than all of them: a mismatch is fixed
 * one toggle at a time, and the next attempt names the next one.
 *
 * Anything ENABLED HERE that the queue does not run is named by its own
 * canonical line, whether or not this file has ever heard of it. That matters
 * for the case this was written for: a package added after this code -- an
 * accessibility filter, say -- would otherwise fall through to "different mod
 * settings than yours" and leave the player hunting a Mods page for which of
 * several toggles the queue objects to. A friendly name is used where one is
 * known, because "widescreen" reads better than its package id, but never at
 * the cost of being unable to name something.
 */
static void gwed_describe_mod_mismatch(const char *mine, const char *want,
                                       char *why, size_t why_cap)
{
    static const struct { const char *prefix; const char *label; } kNames[] = {
        { "gwed.enhancement.widescreen@", "widescreen" },
        { "gwed.localization@",           "the English patch" },
    };
    const char *line;
    size_t i;

    /* Enabled here, not run by the queue. The common case, and the only one
     * the player can fix from their own Mods page. */
    for (line = mine ? mine : ""; *line; ) {
        const char *nl = strchr(line, '\n');
        if (!gwed_mod_set_has_package(want, line)) {
            char named[160];
            for (i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i) {
                if (strncmp(line, kNames[i].prefix, strlen(kNames[i].prefix)))
                    continue;
                snprintf(why, why_cap, "This queue needs %s OFF", kNames[i].label);
                return;
            }
            gwed_mod_line_copy(line, named, sizeof(named));
            snprintf(why, why_cap,
                     "%s is not on this queue's approved list", named);
            return;
        }
        if (!nl) break;
        line = nl + 1;
    }

    /* Run by the queue, missing here. */
    for (line = want ? want : ""; *line; ) {
        const char *nl = strchr(line, '\n');
        if (!gwed_mod_set_has_package(mine, line)) {
            char named[160];
            for (i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i) {
                if (strncmp(line, kNames[i].prefix, strlen(kNames[i].prefix)))
                    continue;
                snprintf(why, why_cap, "This queue needs %s ON", kNames[i].label);
                return;
            }
            gwed_mod_line_copy(line, named, sizeof(named));
            snprintf(why, why_cap, "This queue runs %s -- turn it on to join",
                     named);
            return;
        }
        if (!nl) break;
        line = nl + 1;
    }

    /* Same packages on both sides, different option values -- a language,
     * most likely. */
    snprintf(why, why_cap,
             "This queue runs different mod settings than yours");
}

static void GwedSimAffectingModSet(char *out, size_t cap, int prescribed_widescreen)
{
    char all[2048];
    const char *line = all;
    size_t used = 0;

    out[0] = '\0';
    if (snes_mod_runtime_effective_set_c(all, (uint32_t)sizeof(all)) <= 0)
        return;

    while (*line) {
        const char *nl = strchr(line, '\n');
        size_t len = nl ? (size_t)(nl - line) + 1 : strlen(line);
        /* Diagnostics is the one package deliberately skipped: it observes,
         * it does not participate. Everything else counts, known or not. */
        static const char wide_feature[]="gwed.enhancement.widescreen@1.0.0/widescreen";
        size_t wide_length=sizeof(wide_feature)-1;
        int wide_line=!strncmp(line,wide_feature,wide_length) &&
            (line[wide_length]==' ' || line[wide_length]=='\n' || !line[wide_length]);
        if (!(prescribed_widescreen && wide_line) &&
            strncmp(line, "gwed.diagnostics@", 17) != 0 &&
            strncmp(line, "(none)", 6) != 0) {
            if (used + len < cap) {
                memcpy(out + used, line, len);
                used += len;
                out[used] = '\0';
            }
        }
        if (!nl) break;
        line = nl + 1;
    }
}

/*
 * mods_enabled for an automatch ticket.
 *
 * A ruleset may now PRESCRIBE a mod set (match_caps.mod_set), which is what
 * lets a queue be a widescreen queue, or an English-patch queue, rather than
 * vanilla-or-nothing. The rule is equality, not permission: this build's
 * sim-affecting set must be exactly what the ruleset asks for.
 *
 * Equality in both directions matters. A player MISSING something the queue
 * runs desyncs; so does a player running something extra. "At least" would let
 * the second through.
 *
 * A ruleset with no mod_set means vanilla, and then any sim-affecting feature
 * is a divergence -- which is the v1 behaviour, unchanged.
 *
 * The server cannot verify any of this. It takes this client's word (§5), and
 * the assertion exists so a modified client is making a deliberate false
 * statement rather than exploiting an omission.
 */
#define GWED_FLASHGUARD_PACKAGE "gwed.accessibility.flashguard"
#define GWED_FLASHGUARD_VERSION "1.0.0"

/*
 * The cosmetic allowlist THIS GAME publishes when it hosts a lobby.
 *
 * One entry: the flash-reduction filter. It caps how far the presented picture
 * may move between frames and touches no guest state at all, so a player who
 * needs it runs the identical simulation as one who does not -- which is
 * precisely why it can be exempt from the set two peers compare.
 *
 * Granting it is not a courtesy. A photosensitive player does not get to
 * choose their opponent, and an accessibility filter that required the other
 * side's agreement would be unavailable in exactly the matches it exists for.
 * The alternative to this line is telling that player to pick between the
 * filter and playing online.
 *
 * PINNED TO THE PACKAGE DIGEST wherever the runtime can compute one, as the
 * manifest asks: unpinned, the entry is keyed on an id the client picks for
 * itself, and any package that renames itself to this id inherits the
 * exemption. Unpinned is still not a hole -- the runtime independently refuses
 * a claim whose plugins this binary did not classify as presentation-only, or
 * whose package ships anything but a manifest -- but the digest is what makes
 * the grant name bytes.
 *
 * Nothing else is on this list, and nothing should be added to it that has not
 * been read and shown to leave the guest alone.
 */
static const char *GwedCosmeticAllowList(void)
{
    static char entry[160];
    char digest[80];
    if (entry[0]) return entry;
    if (snes_mod_runtime_package_digest_c(GWED_FLASHGUARD_PACKAGE,
                                          GWED_FLASHGUARD_VERSION,
                                          digest, (uint32_t)sizeof(digest)))
        snprintf(entry, sizeof(entry), "%s@%s#%s", GWED_FLASHGUARD_PACKAGE,
                 GWED_FLASHGUARD_VERSION, digest);
    else
        entry[0] = 0; /* Never grant a digest exemption we could not measure. */
    return entry;
}

static int GwedAutomatchModsEnabled(void *ctx, const char *ruleset_id,
                                    char *why, size_t why_cap)
{
    char mine[1024];
    SnesLobbyRuleset chosen;
    int i, n, found = 0;
    (void)ctx;

    n = snes_lobby_automatch_ruleset_count();
    for (i = 0; i < n; ++i) {
        SnesLobbyRuleset r;
        if (!snes_lobby_automatch_ruleset_get(i, &r)) continue;
        /* NULL/"" selects the first ruleset, matching the client's own rule. */
        if (ruleset_id && ruleset_id[0] && strcmp(r.id, ruleset_id) != 0)
            continue;
        chosen = r;
        found = 1;
        break;
    }
    if (!found) {
        snprintf(why, why_cap, "That queue is no longer offered -- reopen "
                               "netplay to refresh");
        return 1;
    }

    /*
     * The queue's cosmetic grant goes in BEFORE the set is measured.
     *
     * A presentation-only package the ruleset allowlists is not a divergence
     * -- that is the whole meaning of the grant -- and the runtime already
     * leaves an exempt feature out of the effective set. But the grant is
     * per-match state, and at queue time nothing had applied it yet, so the
     * measurement ran against an empty allowlist and refused the player for a
     * filter the queue explicitly permits. The host applies the same list from
     * the caps at launch; this is the same answer, one step earlier.
     *
     * Setting it from the ruleset we are about to queue for is also the
     * correct scope: it is exactly the authority the match will run under.
     */
    snes_mod_runtime_set_cosmetic_allow_c(chosen.caps.mod_cosmetic_allow);

    int wide=chosen.caps.widescreen && chosen.caps.ws_extra>0;
    if(wide != GwedDisplay_IsWidescreenSelected()) {
        snprintf(why,why_cap,"This queue needs Widescreen %s",wide?"ON":"OFF");return 1;
    }
    GwedSimAffectingModSet(mine, sizeof(mine),wide);
    if (gwed_mod_set_equal(mine, chosen.caps.mod_set))
        return 0;

    /* Name the difference. "Your mods do not match" sends a player to a page
     * of toggles with no idea which one to move. */
    gwed_describe_mod_mismatch(mine, chosen.caps.mod_set, why, why_cap);
    return 1;
}


static uint32_t gwed_fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    for (; s && *s; ++s) {
        h ^= (uint32_t)(unsigned char)*s;
        h *= 16777619u;
    }
    return h;
}

static int gwed_publish_identity(void)
{
    char content[2048];
    uint32_t build_fp, content_fp;
    int need;

    /* The WHOLE effective mod set, not just the language. Any mod that patches
     * guest memory is simulation state, and localization is only the one we
     * happened to catch: two peers running different sets cannot stay in sync,
     * whichever mod differs. */
    need = snes_mod_runtime_effective_set_c(content, sizeof(content));
    if (need >= (int)sizeof(content)) {
        /* Never fingerprint a truncated set — two different selections could
         * share a prefix and compare equal, which is worse than not checking. */
        fprintf(stderr, "game: mod set is %d bytes, larger than the %zu-byte "
                "buffer — identity not published\n",
                need, sizeof(content));
        return 0;
    }
    build_fp = gwed_fnv1a(SNESRECOMP_COMPATIBILITY_DIGEST);
#if defined(SNESRECOMP_NET_ROLLBACK)
    /* Captured before the xlate line is appended: check_set parses this as a
     * SELECTION, and the translation identity is an outcome, not something a
     * player can select. */
    {
        static char s_modset[2048];
        snprintf(s_modset, sizeof(s_modset), "%s", content);
        snes_netplay_rb_set_modset(s_modset, &snes_mod_runtime_check_set_c,
                                   &snes_mod_runtime_adopt_set_c);
    }
#endif

    /* Fingerprint what the mods DID, not only what was selected.
     *
     * The selection above says "localization language=en" on both peers as
     * soon as both have the package enabled. It says nothing about whether the
     * translation table was actually found and loaded -- and a peer shipped
     * without translations/ enables the mod, fails to open the table, and runs
     * the game untranslated while reporting an identical set. Both sides then
     * agreed on an identity that described only one of them, the match started,
     * and the peers diverged in guest memory a few seconds in.
     *
     * The xlate identity is "off" unless a table is loaded, so that case now
     * produces different fingerprints and the match is refused with a reason
     * instead of desyncing. Kept OUT of the modset text: that text is parsed
     * by check_set as a selection, and this is an outcome, not a selection. */
    {
        char xlate[32];
        snes_text_xlate_identity_c(xlate, (int)sizeof(xlate));
        /* Appended to `content` itself, not fingerprinted separately.
         *
         * A refusal tells the player to compare the "game: mod set" block in
         * the two logs. If the fingerprint covers something that block does
         * not print, those blocks come out IDENTICAL while the fingerprints
         * differ, and the instruction sends them looking at matching text. The
         * printed identity and the hashed identity have to be the same thing.
         *
         * `content` stops being the modset text at this point; the pure
         * selection is copied out below, before this line is added. */
        int translated=snprintf(content + need, sizeof(content) - (size_t)need,
                               "xlate=%s\n", xlate);
        if(translated<0 || (size_t)translated>=sizeof(content)-(size_t)need)return 0;
        size_t used=strlen(content);
        int written=snprintf(content+used,sizeof(content)-used,
            "gwed-view=extra:%d,sprite-patches:%u\n",g_ws_extra,(unsigned)GwedWsPatch_IsArmed());
        if(written<0 || (size_t)written>=sizeof(content)-used)return 0;
        content_fp = gwed_fnv1a(content);
    }

    fprintf(stderr, "game: build %s (fp=%08x)\n",
            SNESRECOMP_SOURCE_BUILD_ID, (unsigned)build_fp);
    /* Printed in full, not just hashed: a fingerprint says THAT two peers
     * differ, and the text says WHICH mod and which option. */
    fprintf(stderr, "game: mod set (fp=%08x):\n%s",
            (unsigned)content_fp, content);
#if defined(SNESRECOMP_NET_ROLLBACK)
    snes_netplay_rb_set_identity(build_fp, content_fp);
#endif
    return 1;
}


int GwedNetplayReady(char *reason,size_t capacity) {
  if(gwed_publish_identity())return 1;
  snprintf(reason,capacity,"The mod identity is too large to compare safely. Turn off optional mods and try again.");
  return 0;
}
const SnesHostLobbyOpts *GwedLobbyOptions(void) {
  static SnesHostLobbyOpts options;
  options = (SnesHostLobbyOpts){.rematch_set_ready=1, .max_players=2,
      .fill_match_caps=GwedFillMatchCaps, .mods_enabled=GwedAutomatchModsEnabled,
      .cosmetic_allow=GwedCosmeticAllowList(), .temporary_mod_choices=1};
  snes_mod_runtime_set_cosmetic_allow_c(options.cosmetic_allow);
  char sim_set[2048];
  GwedSimAffectingModSet(sim_set,sizeof(sim_set),GwedNetworkMargin()>0);
  fprintf(stderr,"netplay: sim-affecting mod set for automatch:\n%s\n",sim_set);
  fprintf(stderr,"netplay: cosmetic allowlist published when hosting: %s\n",
          options.cosmetic_allow[0]?options.cosmetic_allow:"(none)");
  return &options;
}
#endif
/* Every session, launcher or not: the aspect choice stays local. */
void GwedModsInitialized(void) {
  (void)snes_mod_runtime_network_local_option_c("gwed.enhancement.widescreen", "widescreen", "aspect");
}
int GwedPrepareNetplay(int from_lobby, char *reason, size_t capacity) {
  if(!snes_mod_runtime_begin_temporary_c()) {
    snprintf(reason,capacity,"Unable to prepare the room's mod settings."); return 0;
  }
  s_netplay = 1; s_peer_margin = -1;
#if defined(SNES_HAS_LOBBY_CLIENT)
  const SnesLobbyMatchCaps *caps = from_lobby ? snes_lobby_match_caps() : NULL;
  if (caps && caps->valid) s_peer_margin=caps->ws_extra;
#else
  (void)from_lobby;
#endif
  /* A direct room or legacy lobby without geometry uses one fixed common
   * view. Fit remains local offline; peers cannot derive simulation bounds
   * from different monitors. Selection + effective bounds are fingerprinted
   * before frame 0, so an Off/On mismatch is refused by admission. */
  if(s_peer_margin<0)s_peer_margin=GwedNetworkMargin();
  if(s_peer_margin!=0 && s_peer_margin!=43) {
    snprintf(reason,capacity,"This room uses an unsupported widescreen setting.");return 0;
  }
  GwedDisplay_SetNetplayWsExtra(s_peer_margin);
  return 1;
}
void GwedMachineReady(void) {
  GwedDisplay_SetNetplayWsExtra(s_netplay ? s_peer_margin : -1);
  GwedDisplay_BeginSession(NULL,0,kPpuRenderFlags_NewRenderer);
  GwedWsPatch_SetNetplaySession(s_netplay,s_peer_margin);
  GwedWsPatch_Arm(g_ws_extra);
}
void GwedSessionEnded(void) {
  s_netplay=0; s_peer_margin=-1; snes_mod_runtime_end_temporary_c();
}
