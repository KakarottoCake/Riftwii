/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Slot ownership, the third of the stand-in's four layers (sources, shapes,
 * slot ownership, delivery; notes in #587): for each Wii Remote slot (WPAD's
 * "channel"), whether a real controller, the HOME Menu's stand-in, the
 * permanent stand-in or nobody holds it, and what the game's connect
 * callback has been told. The hooks report what they saw; only this module
 * decides. Free of the hardware, so the host tests run it. */
#ifndef RIFTWII_RTSLOT_H
#define RIFTWII_RTSLOT_H

#include <stdint.h>

#define RTSLOT_SLOTS 4u
#define RTSLOT_NO_SLOT 0xFFFFFFFFu
#define RTSLOT_RETELLS 30u
#define RTSLOT_NO_ERROR 0x7FFFFFFF
#define RTSLOT_EMPTY_READS 30

struct rtslot {
    uint32_t grace;    /* ticks a port may report no controller before its slot's goes (loader-filled) */
    uint32_t present;  /* slots with a GameCube controller behind them, one bit each */
    uint32_t real;     /* slots where a real controller was last found: the stand-in steps aside */
    uint32_t told;     /* slots the game's connect callback last heard are connected (by the stand-in) */
    uint32_t telling;  /* tellings of the game's connect callback under way (PADReads meanwhile leave it to them) */
    /* A real controller's KPAD reads with no error output that brought no
     * samples: since when (low bit set; 0: the last read brought some), how
     * many in a row, and the last one (a gap past `grace` starts over). */
    uint32_t empty_since[RTSLOT_SLOTS];
    uint32_t empty_reads[RTSLOT_SLOTS];
    uint32_t empty_last[RTSLOT_SLOTS];
    uint32_t real_checked;  /* when the real controllers' slots were last rechecked (low bit set), 0: never */
    /* The HOME Menu's stand-in's slot (one bit) when the game knew it as the
     * permanent stand-in's as the HOME stand-in took it, 0: a Classic one. */
    uint32_t home_shaped;
    /* Telling a game again that may hear "connected" before its own
     * callback is set (Punch-Out!!): a slot told and not read since is told
     * again every retell_ticks (loader-filled, 0: never), at most
     * RTSLOT_RETELLS times while its controller stays. */
    uint32_t retell_ticks;
    uint32_t heard;                  /* slots the game read since they were told, one bit each */
    uint32_t told_at[RTSLOT_SLOTS];  /* when each was told (low bit set), 0: not noted yet */
    uint32_t retells[RTSLOT_SLOTS];  /* times told again since its controller came */
    uint32_t retell;                 /* slots due to be told "connected" again; `told` stays set meanwhile */
    /* When the game last read a Wii controller through a hook (low bit set),
     * 0: never; when the first sleep that asked was; quiet already reached
     * (kept until the next read, so the time base wrapping round can't make
     * an old time look recent). */
    uint32_t wii_read, quiet_from;
    uint32_t quiet_reached;
    uint32_t probe_counts[RTSLOT_SLOTS];  /* answers each slot has had (rtslot_probe_count) */
    /* Slots whose "connected" being told now is a retell: the first one was
     * delivered, so a retell the game's callback can't take yet leaves the
     * slot told (and the retell due), not unannounced (CodeRabbit CLI). */
    uint32_t retelling;
    /* "Connected only" (a pack does the controls: it reads the GameCube
     * ports itself): the stand-in's slots are connected and told as usual,
     * but a controller found there (the pack answering WPADProbe or filling
     * KPAD) is never a real Wii Remote taking the slot back. The other
     * layers keep the input at rest (rtgcwii_pads) and leave the pack's
     * samples to the game (pad_hook). Loader-filled. */
    uint32_t inputless;
};

/* --- Who holds a slot. */

/* Decided in one place for every hook: a real controller first (its samples
 * are the game's, the HOME Menu's stand-in included: CodeRabbit on #609),
 * then the HOME Menu's stand-in on its own slot (`home`: rthome_stand_in's
 * slot, RTSLOT_NO_SLOT for none), then the permanent stand-in where a
 * controller is plugged in, else nobody. */
enum rtslot_owner { RTSLOT_NOBODY, RTSLOT_REAL, RTSLOT_HOME, RTSLOT_STANDIN };
enum rtslot_owner rtslot_owner(const struct rtslot* s, uint32_t slot, uint32_t home);

/* The slots the permanent stand-in holds (plugged in, no real controller),
 * one bit each; rtslot_on: whether it holds `slot`. */
uint32_t rtslot_standin_slots(const struct rtslot* s);

/* The GameCube ports the game's own PADRead is shown empty in the Wii
 * controller choices (one bit each): those whose controller the permanent
 * stand-in plays as a Wii controller, so a game that reads both kinds
 * (Mario Kart Wii) gets one player per person. None with "connected only"
 * (inputless: a pack reads the ports itself), and not one whose slot a
 * real controller holds: that GameCube controller isn't playing as it, so
 * it stays the game's GameCube controller, as before. */
uint32_t rtslot_pad_hidden(const struct rtslot* s);
int rtslot_on(const struct rtslot* s, uint32_t slot);

/* --- A real controller's evidence. */

/* WPADProbe(`slot`) answered `result` (0 a controller, -1 none, -2 busy):
 * a real controller there wins over the stand-in. When it goes again, the
 * stand-in is announced afresh (the game's library told the game that
 * slot's controller left). */
void rtslot_probed(struct rtslot* s, uint32_t slot, int32_t result);

/* How many answers `slot` has had (rtslot_probed counts them): taken
 * before a probe whose answer is applied later, so a newer answer in
 * between isn't undone by the older one. */
uint32_t rtslot_probe_count(const struct rtslot* s, uint32_t slot);

/* A KPAD read on `slot` returned `result` samples, `error` its WPAD error
 * where the read gives one (RTSLOT_NO_ERROR otherwise): samples mean a real
 * controller is there; "no controller" (-1) means it left. A read with no
 * error output can't say so: there, a real controller whose reads bring no
 * samples for `grace` ticks and RTSLOT_EMPTY_READS reads in a row has left
 * too (a game that stops calling WPADProbe would otherwise keep the stand-in
 * away). */
void rtslot_kpad_read(struct rtslot* s, uint32_t slot, int32_t result, int32_t error, uint32_t now);

/* The game's own WPADRead of `slot` answered `error` (0: a report, -1: no
 * controller), its report blank (all zeros) or not. Returns 1 when the
 * game's own report stays: a real Wii Remote's, or, in connected-only mode,
 * the pack's own report on a slot the stand-in still owns. It says nothing
 * about who holds the slot: rtslot_owner does (CodeRabbit on #650). */
int rtslot_wpad_read(struct rtslot* s, uint32_t slot, int32_t error, int blank);

/* Whether the real controllers' slots are due a check of their own (the
 * game's WPADProbe): some games stop reading a slot once their library
 * reports it gone, so its hooked reads and probes never tell the stand-in
 * the Wii Remote turned off. Every 250 ms while a slot is real; `now` is
 * noted when it is due. */
int rtslot_real_check_due(struct rtslot* s, uint32_t now, uint32_t ticks_per_ms);

/* That recheck runs the game's WPADProbe, with interrupts as the hook found
 * them (on at a read, off at a sleep; WPADProbe turns them off itself
 * around the channel's state): begin notes where the slot's answers stand,
 * and its answer counts only if no newer one came meanwhile (CodeRabbit on
 * #610). */
uint32_t rtslot_recheck_begin(const struct rtslot* s, uint32_t slot);
void rtslot_rechecked(struct rtslot* s, uint32_t slot, int32_t result, uint32_t begun);

/* --- Telling the game. */

/* The next change the game's connect callback should hear, one at a time
 * from what is true now (so a PADRead nested in another, from an SI
 * callback, can't leave a stale "gone" last): 1 with `slot` and `reason` (0
 * connected, -1 gone), noted as told; 0 when there is none. Slots in `skip`
 * are passed over this time; slots in `keep` are never reported gone. */
int rtslot_next_change(struct rtslot* s, uint32_t skip, uint32_t keep, uint32_t* slot, int32_t* reason);

/* rtslot_next_change with the HOME Menu's rule applied: its slot (`home`) is
 * never told "gone" while it is up, and where it holds the slot in another
 * shape than the permanent stand-in's (`remote_shapes`: the Wii Remote
 * forms, whose HOME stand-in may be a Classic Controller), the permanent
 * stand-in's "connected" there waits until it ends (CodeRabbit on #610 and
 * #616). `skip`: slots passed over this pass. */
int rtslot_next_tell(struct rtslot* s, uint32_t home, int remote_shapes, uint32_t skip, uint32_t* slot,
                     int32_t* reason);

/* After the hook tried to tell `slot` `reason` (`delivered`: the game had a
 * callback to take it): what comes next. Not delivered: it stays to be told
 * at the next pass. Delivered "connected" on a slot still announced as the
 * stand-in's: the attachment is told too. Delivered "gone" on a slot a real
 * controller took meanwhile: "connected" again, so the game hears last that
 * a controller is there. */
enum rtslot_after { RTSLOT_AFTER_NOTHING, RTSLOT_AFTER_EXTENSION, RTSLOT_AFTER_CONNECTED };
enum rtslot_after rtslot_told(struct rtslot* s, uint32_t slot, int32_t reason, int delivered);

/* A corrective "connected" (rtslot_told's RTSLOT_AFTER_CONNECTED) was just
 * delivered for `slot`: if the real controller has left meanwhile, the slot
 * counts as told, so the next pass tells the game "gone" (the last word it
 * heard is then the slot's real state; CodeRabbit, fork #22). */
void rtslot_corrected(struct rtslot* s, uint32_t slot);

/* The callback couldn't take a "connected" (rtslot_not_told: told again
 * next time) or a "gone" (rtslot_still_told: it counts as told connected
 * until then). */
void rtslot_not_told(struct rtslot* s, uint32_t slot);
void rtslot_still_told(struct rtslot* s, uint32_t slot);

/* All changes at once, for a caller that tells them together: the slots to
 * report gone (*leave) and connected (*join), one bit each, noted as told.
 * A slot a real controller took is neither: the game's library tells it. */
void rtslot_connect_change(struct rtslot* s, uint32_t* leave, uint32_t* join);

/* One telling at a time: the HOME Menu's news and the permanent stand-in's
 * (a PADRead nested in the game's callback leaves its own telling to the
 * one running). A count, not a flag: two threads telling at once each take
 * off only their own share. */
int rtslot_tell_busy(const struct rtslot* s);
void rtslot_tell_take(struct rtslot* s);
void rtslot_tell_give(struct rtslot* s);

/* The game read the stand-in on `slot` (a KPAD read or WPADRead gave it): it
 * has heard of it, and isn't told again. */
void rtslot_heard(struct rtslot* s, uint32_t slot);

/* At each PADRead: a slot told and not read since, retell_ticks after the
 * telling, is due to be told "connected" again (at most RTSLOT_RETELLS
 * times while its controller stays); it still counts as told. */
void rtslot_retell(struct rtslot* s, uint32_t now);

/* --- The HOME Menu's stand-in. */

/* The slots the game knows as the permanent stand-in's: held now, told of
 * and not yet told gone, and the HOME stand-in's own when it took one of
 * these. */
uint32_t rtslot_shaped(const struct rtslot* s);

/* The HOME Menu's stand-in takes `slot` (RTSLOT_SLOTS or more: none): the
 * shape it takes it in (the permanent stand-in's, or a Classic
 * Controller's) is kept until it next takes one, whatever is plugged in or
 * unplugged meanwhile (Cake's review of #610); rtslot_home_keeps_shape:
 * whether it has the permanent stand-in's shape on `slot`. */
void rtslot_home_took(struct rtslot* s, uint32_t slot);
int rtslot_home_keeps_shape(const struct rtslot* s, uint32_t slot);

/* The slot the game should hear the HOME Menu's stand-in on (`home`, or
 * RTSLOT_NO_SLOT): not one the permanent stand-in holds or has told the
 * game of, which the game has already. In the Wii Remote forms
 * (`remote_shapes`) a HOME stand-in that took a free slot in its own
 * Classic shape keeps that claim while it lasts, though a GameCube
 * controller plugs in there: the game hears the Classic one gone only when
 * the HOME Menu ends (CodeRabbit on #610). Nor one a real Wii Remote
 * holds, whose library tells the game of it (CodeRabbit, fork #22). */
uint32_t rtslot_home_announced(const struct rtslot* s, uint32_t home, int remote_shapes);

/* The HOME Menu's stand-in leaving `slot`: "gone" is told unless a real
 * controller is there now (CodeRabbit on #610), or the permanent stand-in
 * has told the game it's connected (a GameCube controller there while the
 * HOME Menu was up: its own "gone" comes when that one leaves; CodeRabbit,
 * fork #22). */
int rtslot_home_may_leave(const struct rtslot* s, uint32_t slot);

/* --- The quiet rule (later-WPAD games' sleeps). */

/* The game read a Wii controller through a hook at `now`. */
void rtslot_wii_read(struct rtslot* s, uint32_t now);

/* Whether a sleep should read the pads in a game whose connect callback is
 * the later WPAD's: only while the game itself is quiet, so one that reads
 * nothing until its callback hears of a controller (Mario Strikers
 * Charged) gets the read that announces the stand-in, and one that reads
 * WPAD every frame (LEGO Star Wars: The Complete Saga) never does. Quiet:
 * no Wii controller read in 3 s since its last, or none at all 5 s after
 * the first sleep that asked. */
int rtslot_quiet_due(struct rtslot* s, uint32_t now, uint32_t ticks_per_ms);

/* --- Slots RiftWii reads itself (a real Classic Controller, #658). */

/* A slot whose Wii Remote has a Classic Controller playing as a GameCube
 * controller or as a Wii Remote is shown to the game as empty, and the pad
 * code reads the Classic Controller there itself. That slot's data format
 * (what kind of report the Wii Remote sends, and how big) is then shared:
 * the game asks WPADSetDataFormat for one, and RiftWii needs the Classic
 * Controller's. These rules decide who set it, what to ask for, and how much
 * of a report the game's own reads may get, so a game never gets a report
 * larger than the format it asked for (CodeRabbit on fork #27). The hooks
 * report what they saw and do what these return; interrupts are theirs. */

/* Data formats: 0 to 2 a bare Wii Remote's, 3 to 5 a Nunchuk's, 6 to 8 a
 * Classic Controller's (each: buttons, with acceleration, with the camera
 * too); past 8 a later device's, whose report size isn't known here. And
 * each kind's report size as WPADRead copies it. */
#define RTSLOT_NO_FORMAT 0xFFFFFFFFu
#define RTSLOT_FORMAT_NUNCHUK 3u
#define RTSLOT_FORMAT_CLASSIC 6u
#define RTSLOT_FORMAT_KNOWN_LAST 8u
#define RTSLOT_REPORT_CORE 42u
#define RTSLOT_REPORT_NUNCHUK 50u
#define RTSLOT_REPORT_CLASSIC 54u

/* The report size WPADRead copies for data `format`, 0 for a later
 * device's (past RTSLOT_FORMAT_KNOWN_LAST). */
static inline uint32_t rtslot_report_bytes(uint32_t format) {
    return format < RTSLOT_FORMAT_NUNCHUK  ? RTSLOT_REPORT_CORE
           : format < RTSLOT_FORMAT_CLASSIC ? RTSLOT_REPORT_NUNCHUK
           : format <= RTSLOT_FORMAT_KNOWN_LAST ? RTSLOT_REPORT_CLASSIC
                                                : 0;
}

/* WPAD's answer when no Wii Remote is on the slot. */
#define RTSLOT_WPAD_NO_CONTROLLER (-1)
/* What a slot reports in when that isn't known: taken as possibly a
 * Classic Controller's of RiftWii's until WPAD takes a format there or a
 * KPAD status shows one. */
#define RTSLOT_FORMAT_UNKNOWN 0xFFu

/* Each slot's data format is three facts, kept apart: what the slot reports
 * in now (what WPAD last took, or a KPAD status showed), the game's own
 * format (what WPAD last took for the game), and the game's calls under way.
 * Whose format is there follows from them (a Classic Controller's the game
 * didn't have taken for itself is RiftWii's), and one step a poll
 * (rtslot_reconcile) asks WPAD for the format the slot should have when it
 * has another, one call at a time. A refused ask, a Classic Controller taken
 * off, or one put back on needs nothing of its own: the next poll asks
 * again (these had each been a special case, and CodeRabbit kept finding
 * gaps between them on #670). */
struct rtslot_wpad {
    /* The format each slot reports in, as WPAD last took it or a KPAD status
     * showed it (0, WPAD's first, at first; RTSLOT_FORMAT_UNKNOWN). */
    uint8_t format[RTSLOT_SLOTS];
    /* The format WPAD last took for the game's own call on each slot (0
     * until it asks), and the smallest its calls under way asked for: two
     * calls at once may be taken in either order. */
    uint8_t game[RTSLOT_SLOTS];
    uint8_t asking[RTSLOT_SLOTS];
    /* When RiftWii last asked on each slot, or a Classic Controller's format
     * was taken there (low bit set), 0: never. */
    uint32_t asked[RTSLOT_SLOTS];
    /* Slots with RiftWii's own ask under way, one bit each, and those where
     * a call of the game's started while it was. */
    uint32_t busy;
    uint32_t overtaken;
    /* Slots where the game's own format was taken while an ask of
     * RiftWii's was under way: either may have reached WPAD last, so the
     * game's is asked for again until WPAD takes it, whatever a KPAD status
     * shows meanwhile (one KPAD kept from before may show either: CodeRabbit
     * CLI and on #670). */
    uint32_t restore;
    /* The game's WPADSetDataFormat calls under way on each slot (started,
     * not yet come back). */
    uint8_t pending[RTSLOT_SLOTS];
};

/* Whether the game is shown nothing on `slot` (RiftWii holds it and reads
 * its Classic Controller itself), where the pad code can read the Classic
 * Controller without the game (`reads`: the game's WPADRead hooked, or its
 * KPAD read), since a game shown nothing there stops reading it. As a
 * GameCube controller (`gamecube_form`): while it plays in a port (a bit in
 * `playing`, from the sources layer's placement) and the HOME Menu by the
 * controller is in (`home_on`; its stand-in is how the Classic Controller's
 * HOME opens the game's HOME Menu there); one with no port is the game's own
 * Classic Controller (CodeRabbit CLI and on #670), which takes no one's
 * place. In the Wii Remote choices: wherever a Classic Controller is there
 * (a bit in `present`), playing or not: the slot's number is then whoever
 * plays as it, so one that came when every number was taken has none and
 * does nothing until one is free, and whoever is playing keeps playing
 * (Grant, 3 Dec; CodeRabbit on #670: shown to the game, it took over its
 * own Wii Remote's number from the GameCube controller or Classic
 * Controller playing as it). */
int rtslot_classic_hidden(uint32_t playing, uint32_t present, uint32_t slot, int reads, int gamecube_form,
                          int home_on);

/* The Classic Controller's format matching `format`: a bare Wii Remote's or
 * a Nunchuk's as 6 to 8 (the same with the Classic Controller's data);
 * RTSLOT_NO_FORMAT for any other (one of its own already, or a later
 * device's, which isn't changed). */
uint32_t rtslot_classic_format(uint32_t format);

/* The game's WPADSetDataFormat(`slot`, `format`) as it starts: its ask is
 * noted (rtslot_game_read's bound: the smallest of the calls under way),
 * and where `classic` (a Classic Controller there that RiftWii reads, and
 * the game's HOME Menu not running) a bare Wii Remote's or a Nunchuk's
 * becomes the Classic Controller's matching one, so the game and RiftWii
 * don't take turns switching it (Mario Kart Wii). Returns the format to
 * hand WPAD; it becomes the slot's only once WPAD takes it
 * (rtslot_game_format_result). No ask of RiftWii's goes out on the slot
 * while the call is under way. */
uint32_t rtslot_game_asks(struct rtslot_wpad* s, uint32_t slot, uint32_t format, int classic);

/* That call came back `result` (0: taken), having asked WPAD for `asked`
 * where the game asked for `game`. Taken: `asked` is what the slot reports
 * in (not known where an ask of RiftWii's was taken while it was under
 * way), and `game` the game's own. Refused: nothing changes. Once no other
 * call is under way, only the format WPAD took for the game bounds its
 * reads. */
void rtslot_game_format_result(struct rtslot_wpad* s, uint32_t slot, uint32_t game, uint32_t asked, int32_t result,
                               uint32_t now);

/* The game's WPADSetDataFormat call on `slot` for `game` came back done
 * though WPAD refused it (no Wii Remote: a stand-in plays there and
 * takes it): what the slot reports in stays as WPAD last took it, and
 * `game` is the game's own, bounding its reads (CodeRabbit on #670: a
 * Nunchuk's 50 bytes kept as the bound after the game asked for a bare
 * Wii Remote's 42). Call after rtslot_game_format_result. */
void rtslot_game_format_shown(struct rtslot_wpad* s, uint32_t slot, uint32_t game);

/* RiftWii's own ask of `ask` on `slot` (through WPADSetDataFormat's
 * original, not the hooked entry; rtslot_reconcile) came back `result`.
 * Taken: the slot reports in it, or, where a call of the game's started
 * while it was under way, in whichever reached WPAD last (not known). No
 * Wii Remote there: not known either (one put back on may report in any).
 * Refused (busy): as before. A format not known is asked for again by the
 * next reconcile, the game's reads bounded meanwhile. */
void rtslot_own_format_result(struct rtslot_wpad* s, uint32_t slot, uint32_t ask, int32_t result);

/* A KPAD status showed `slot` reporting in `format`: noted as the slot's,
 * but not, within `interval` of a Classic Controller's being taken, a bare
 * one or another Classic Controller's (KPAD may still hold a sample from
 * before the switch). */
void rtslot_format_seen(struct rtslot_wpad* s, uint32_t slot, uint32_t format, uint32_t interval, uint32_t now);

/* The Classic Controller on `slot` was taken off its Wii Remote: a format
 * of RiftWii's there is no longer known (put back on, it may report in
 * WPAD's first), so the next reconcile asks for what the slot should be. */
void rtslot_classic_gone(struct rtslot_wpad* s, uint32_t slot);

/* The format `slot` should report in: with `classic` (a Classic Controller
 * there that plays for RiftWii: a port in the GameCube controller choice, a
 * number in the Wii Remote choices), the game's own with the Classic
 * Controller's data (rtslot_classic_format; one of its own, or a later
 * device's, as it is). Without, the game's own where the slot reports in a
 * format of RiftWii's or one not known (a Classic Controller taken off, or
 * one with nowhere to play: CodeRabbit on #670), else what it reports in
 * now. */
uint32_t rtslot_wanted_format(const struct rtslot_wpad* s, uint32_t slot, int classic);

/* From the game's thread, interrupts off, each poll: the format to ask WPAD
 * for on `slot` now (rtslot_wanted_format, where the slot reports in
 * another), RTSLOT_NO_FORMAT for none. Nothing while `hold` (the game's
 * HOME Menu runs: its own format stands then), while a call is under way
 * on the slot (the game's or RiftWii's), or within `interval` of the last
 * ask. With the game's format owed back and no Classic Controller of
 * RiftWii's there, it is asked for even where the slot seems to report in
 * it (a stale KPAD status). An ask it returns is under way until
 * rtslot_own_format_result. */
uint32_t rtslot_reconcile(struct rtslot_wpad* s, uint32_t slot, int classic, int hold, uint32_t interval,
                          uint32_t now);

/* The game's own WPADRead on `slot`: how its report is to be made.
 * RTSLOT_READ_EMPTY: as an empty slot's (`empty`: shown nothing there).
 * RTSLOT_READ_GAMES: the original runs as it is (a later device's format
 * the game asked for, which RiftWii never changes). Otherwise through
 * RiftWii's buffer, no more than `*bytes` (the smaller of the format WPAD
 * last took for the game and the smallest its calls under way asked for; a
 * later device's, past 8, leaves it to the other): RTSLOT_READ_COPY as WPAD
 * sends it (the format is the game's own, and the Classic Controller plays
 * nowhere else or there is none: RiftWii may ask for its format between
 * this answer and WPAD's copy, CodeRabbit on #670),
 * RTSLOT_READ_AS_REMOTE as a bare Wii Remote's (the format is RiftWii's
 * Classic Controller one, or the Classic Controller `plays` as a GameCube
 * controller in a port: the game gets it there, not here too; CodeRabbit
 * on #670). */
enum rtslot_read { RTSLOT_READ_GAMES, RTSLOT_READ_EMPTY, RTSLOT_READ_COPY, RTSLOT_READ_AS_REMOTE };

/* The size of the game's report on `slot` (rtslot_game_read's bound), 0
 * for a later device's format (or no such slot). */
uint32_t rtslot_game_bytes(const struct rtslot_wpad* s, uint32_t slot);
enum rtslot_read rtslot_game_read(const struct rtslot_wpad* s, uint32_t slot, int empty, int present, int plays,
                                  uint32_t* bytes);

/* Whether `format` is a Classic Controller's (6 to 8). */
static inline int rtslot_is_classic(uint32_t format) {
    return format >= RTSLOT_FORMAT_CLASSIC && format <= RTSLOT_FORMAT_KNOWN_LAST;
}

/* Whether `slot` (below RTSLOT_SLOTS) reports in a Classic Controller's
 * format the game didn't have WPAD take for itself: RiftWii's, whoever's
 * call set it. */
static inline int rtslot_ours(const struct rtslot_wpad* s, uint32_t slot) {
    return rtslot_is_classic(s->format[slot]) && s->format[slot] != s->game[slot];
}

/* Whether `slot` (below RTSLOT_SLOTS) may report in a Classic Controller's
 * format of RiftWii's: it does, or what it reports in isn't known (the
 * game's reads stay bounded until it is). The game's reads there go
 * through RiftWii's buffer (rtslot_game_read), and a format of RiftWii's
 * goes back to the game's (rtslot_wanted_format). Inline so the runtime's
 * code stays as small as when it was private to rtslot.c. */
static inline int rtslot_maybe_ours(const struct rtslot_wpad* s, uint32_t slot) {
    return rtslot_ours(s, slot) || s->format[slot] == RTSLOT_FORMAT_UNKNOWN;
}

/* Whether the game has stopped reading a channel: its last read's stamp
 * (`*stamp`, the time with the low bit set, 0: none) is 0, or `quiet` or
 * more old at `now`. A stamp found that old is cleared, so it stays
 * "stopped" until the game reads again: kept, the time base's wrap (about
 * 70 s) would make it look new again (CodeRabbit CLI on #670). Inline:
 * the one caller is the pad code's poll, where every byte counts. */
static inline int rtslot_reads_stopped(uint32_t* stamp, uint32_t now, uint32_t quiet) {
    if (*stamp == 0) return 1;
    if (now - (*stamp & ~1u) < quiet) return 0;
    *stamp = 0;
    return 1;
}

#endif
