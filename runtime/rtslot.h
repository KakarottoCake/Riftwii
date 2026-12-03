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

struct rtslot_wpad {
    /* The format each slot reports in, as WPAD last took it or a KPAD status
     * showed it (0, WPAD's first, at first). */
    uint8_t format[RTSLOT_SLOTS];
    /* The format the game itself last had WPAD take on each slot (0 until it
     * asks), and the one its latest WPADSetDataFormat call asked for, noted
     * as the call starts: two calls at once may be taken in either order. */
    uint8_t game[RTSLOT_SLOTS];
    uint8_t asking[RTSLOT_SLOTS];
    /* When a Classic Controller's format was last asked for or taken on each
     * slot (low bit set), 0: never. */
    uint32_t asked[RTSLOT_SLOTS];
    /* Slots whose format RiftWii set (its own ask, or the game's changed to
     * a Classic Controller's), one bit each; one the game asked for itself
     * and WPAD took isn't. */
    uint32_t ours;
    /* Slots whose Classic Controller's format is to be asked for. */
    uint32_t due;
    /* The game's WPADSetDataFormat calls under way on each slot (started,
     * not yet come back): a refused one stops bounding the game's reads only
     * when no other call is under way, which may have asked for the same
     * format (CodeRabbit on #670). */
    uint8_t pending[RTSLOT_SLOTS];
};

/* Whether the game is shown nothing on `slot` (RiftWii holds it and reads
 * its Classic Controller itself): its Classic Controller plays (a bit in
 * `playing`, from the sources layer's placement) and the pad code can read
 * it without the game (`reads`: the game's WPADRead hooked, or its KPAD
 * read), since a game shown nothing there stops reading it. As a GameCube
 * controller (`gamecube_form`) only while the HOME Menu by the controller
 * is in (`home_on`): its stand-in is how the Classic Controller's HOME opens
 * the game's HOME Menu there. One that plays in no port isn't hidden: it's
 * the game's own Classic Controller, so the person still has a controller
 * (CodeRabbit CLI and on #670). */
int rtslot_classic_hidden(uint32_t playing, uint32_t slot, int reads, int gamecube_form, int home_on);

/* The Classic Controller's format matching `format`: a bare Wii Remote's or
 * a Nunchuk's as 6 to 8 (the same with the Classic Controller's data);
 * RTSLOT_NO_FORMAT for any other (one of its own already, or a later
 * device's, which isn't changed). */
uint32_t rtslot_classic_format(uint32_t format);

/* A Classic Controller on `slot` reporting in `format`: the format to ask
 * WPAD for (rtslot_classic_format), at most once every `interval` ticks;
 * RTSLOT_NO_FORMAT when there is nothing to ask, or it was asked too
 * lately. */
uint32_t rtslot_classic_ask(struct rtslot_wpad* s, uint32_t slot, uint32_t format, uint32_t interval, uint32_t now);

/* The game's WPADSetDataFormat(`slot`, `format`) as it starts: its ask is
 * noted (rtslot_game_read's bound), and where `classic` (a Classic
 * Controller there that RiftWii reads, and the game's HOME Menu not
 * running) a bare Wii Remote's or a Nunchuk's becomes the Classic
 * Controller's matching one, so the game and RiftWii don't take turns
 * switching it (Mario Kart Wii). Any ask of RiftWii's due there is dropped:
 * the game's stands. Returns the format to hand WPAD; it becomes the
 * slot's only once WPAD takes it (rtslot_game_format_result). */
uint32_t rtslot_game_asks(struct rtslot_wpad* s, uint32_t slot, uint32_t format, int classic);

/* That call came back `result` (0: taken), having asked WPAD for `asked`
 * where the game asked for `game`. Taken: `asked` is the slot's, RiftWii's
 * where it differs from the game's, and the game's noted. Refused (busy):
 * the slot still reports in the format noted before, and a Classic
 * Controller there (`present`) has its own asked for again. Once no other
 * call is under way, only the format WPAD took for the game bounds its
 * reads. */
void rtslot_game_format_result(struct rtslot_wpad* s, uint32_t slot, uint32_t game, uint32_t asked, int32_t result,
                               int present, uint32_t now);

/* RiftWii's own ask of `ask` on `slot` (through WPADSetDataFormat's
 * original, not the hooked entry) came back `result`. Taken: the slot's,
 * RiftWii's when a Classic Controller's other than the game's own format,
 * the game's when that or the way back.
 * Refused: a Classic Controller's ask notes its bare match (8 from 2), so
 * the next ask is the same one again; a refused way back (to a Classic
 * Controller's format of the game's too) leaves RiftWii's noted, so it is
 * asked again. */
void rtslot_own_format_result(struct rtslot_wpad* s, uint32_t slot, uint32_t ask, int32_t result);

/* A KPAD status showed `slot` reporting in `format`: noted as the slot's,
 * but not a bare one within `interval` of a Classic Controller's being
 * taken (KPAD may still hold a sample from before the switch). */
void rtslot_format_seen(struct rtslot_wpad* s, uint32_t slot, uint32_t format, uint32_t interval, uint32_t now);

/* The Classic Controller on `slot` was read: `found` (a sample) asks for
 * its format where the slot's isn't one of its own and asking is `on` (the
 * loader found what it needs); gone, nothing of its own is asked for any
 * more, and put back on it may report in WPAD's first format again. */
void rtslot_classic_found(struct rtslot_wpad* s, uint32_t slot, int on);
void rtslot_classic_gone(struct rtslot_wpad* s, uint32_t slot);

/* From the game's thread, interrupts off: the format to ask WPAD for on
 * `slot` now, RTSLOT_NO_FORMAT for none. A due Classic Controller's where
 * `may_ask` (RiftWii may set the format there, and the game's HOME Menu
 * isn't running: its own format stands then and the ask stays due; so it
 * does while only the interval holds it back). Else,
 * where `way_back` (a Classic Controller with nowhere to play now: no
 * number for it in the Wii Remote choices, no free port in the GameCube
 * controller choice), the game's own format back (`back`, one of WPAD's
 * known formats, a Classic Controller's included; WPAD's first for a later
 * device's), only from a Classic Controller's format
 * RiftWii set, at most every `interval` ticks. */
uint32_t rtslot_due_format(struct rtslot_wpad* s, uint32_t slot, int may_ask, int way_back, uint32_t back,
                           uint32_t interval, uint32_t now);

/* The game's own WPADRead on `slot`: how its report is to be made.
 * RTSLOT_READ_EMPTY: as an empty slot's (`empty`: shown nothing there).
 * RTSLOT_READ_GAMES: the original runs as it is (no Classic Controller,
 * `present` 0, and a format that isn't RiftWii's; or a later device's
 * format the game asked for). Otherwise through RiftWii's buffer, no more
 * than `*bytes` (the smaller of the format WPAD last took for the game and
 * the one its latest call asked for; a later device's, past 8, leaves it to
 * the other): RTSLOT_READ_COPY as WPAD sends it (the format is the game's
 * own, and the Classic Controller plays nowhere else), RTSLOT_READ_AS_REMOTE
 * as a bare Wii Remote's (the format is RiftWii's Classic Controller one, or
 * the Classic Controller `plays` as a GameCube controller in a port: the
 * game gets it there, not here too; CodeRabbit on #670). */
enum rtslot_read { RTSLOT_READ_GAMES, RTSLOT_READ_EMPTY, RTSLOT_READ_COPY, RTSLOT_READ_AS_REMOTE };
enum rtslot_read rtslot_game_read(const struct rtslot_wpad* s, uint32_t slot, int empty, int present, int plays,
                                  uint32_t* bytes);

/* In the Wii Remote choices, whether the game's WPADRead on `slot` is left
 * out (the stand-in's report goes there): where it's `hidden`, and where a
 * Classic Controller (`present`) still reports in its own larger format
 * RiftWii set, until the game's is back. */
int rtslot_keeps_read(const struct rtslot_wpad* s, uint32_t slot, int hidden, int present);

#endif
