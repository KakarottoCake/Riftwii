/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Who holds each Wii Remote slot, and what the game has been told
 * (rtslot.h): the stand-ins' one place for those decisions. */
#include "rtslot.h"

/* Ticks since a time noted with its low bit set (so 0 can mean "none"). */
static uint32_t rtslot_elapsed(uint32_t now, uint32_t noted) { return now - (noted & ~1u); }

uint32_t rtslot_probe_count(const struct rtslot* s, uint32_t channel) {
    return channel < RTSLOT_SLOTS ? s->probe_counts[channel] : 0u;
}

void rtslot_probed(struct rtslot* s, uint32_t channel, int32_t result) {
    uint32_t bit;
    if (channel >= RTSLOT_SLOTS || result == -2) return;  /* busy: no answer either way */
    ++s->probe_counts[channel];
    bit = 1u << channel;
    /* Connected only: a controller found on a slot with a GameCube
     * controller behind it is the pack's, not a real one; on any other slot
     * it's a real Wii Remote, which keeps its slot (CodeRabbit CLI). */
    if (result == 0 && s->inputless && (s->present & bit)) {
        /* A real Wii Remote that held the slot first (a GameCube controller
         * plugged in behind it later) keeps it, and its run of empty reads
         * starts over, as any probe that finds it does (CodeRabbit, fork
         * #25). */
        if (s->real & bit) {
            s->empty_since[channel] = 0;
            s->empty_reads[channel] = 0;
        }
        return;
    }
    if (result == 0) {
        s->real |= bit;
        /* A controller there now: any count of empty reads starts over. */
        s->empty_since[channel] = 0;
        s->empty_reads[channel] = 0;
    } else if (s->real & bit) {
        /* The real controller left, and the game's library told the game
         * so: the stand-in is announced again. */
        s->real &= ~bit;
        s->told &= ~bit;
        s->empty_since[channel] = 0;
        s->empty_reads[channel] = 0;
        /* Its "connected" retells start afresh too, as for a newly plugged
         * GameCube controller: a real Wii Remote that came and went between
         * two retell passes mustn't leave the new announcement with the old
         * one's spent budget (CodeRabbit on #650). */
        s->heard &= ~bit;
        s->retell &= ~bit;
        s->told_at[channel] = 0;
        s->retells[channel] = 0;
    }
}

int rtslot_on(const struct rtslot* s, uint32_t channel) {
    if (channel >= RTSLOT_SLOTS) return 0;
    return ((s->present & ~s->real) >> channel) & 1u;
}

uint32_t rtslot_shaped(const struct rtslot* s) { return (s->present & ~s->real) | s->told | s->home_shaped; }

void rtslot_home_took(struct rtslot* s, uint32_t channel) {
    s->home_shaped = 0;
    if (channel < RTSLOT_SLOTS) s->home_shaped = rtslot_shaped(s) & (1u << channel);
}

int rtslot_home_keeps_shape(const struct rtslot* s, uint32_t channel) {
    return channel < RTSLOT_SLOTS && ((s->home_shaped >> channel) & 1u);
}

void rtslot_connect_change(struct rtslot* s, uint32_t* leave, uint32_t* join) {
    const uint32_t now_on = s->present & ~s->real;
    *join = now_on & ~s->told;
    /* Only channels it was told about and no real controller holds. */
    *leave = s->told & ~now_on & ~s->real;
    s->told = (s->told | *join) & ~*leave;
}

void rtslot_wii_read(struct rtslot* s, uint32_t now) {
    s->wii_read = now | 1u;
    s->quiet_reached = 0;
}

int rtslot_quiet_due(struct rtslot* s, uint32_t now, uint32_t ticks_per_ms) {
    if (s->quiet_reached) return 1;
    if (s->wii_read != 0) {
        s->quiet_reached = rtslot_elapsed(now, s->wii_read) >= 3000u * ticks_per_ms;
        return (int)s->quiet_reached;
    }
    if (s->quiet_from == 0) {
        s->quiet_from = now | 1u;
        return 0;
    }
    s->quiet_reached = rtslot_elapsed(now, s->quiet_from) >= 5000u * ticks_per_ms;
    return (int)s->quiet_reached;
}

int rtslot_real_check_due(struct rtslot* s, uint32_t now, uint32_t ticks_per_ms) {
    if (s->real == 0) return 0;
    if (s->real_checked != 0 && rtslot_elapsed(now, s->real_checked) < 250u * ticks_per_ms) return 0;
    s->real_checked = now | 1u;
    return 1;
}

int rtslot_next_change(struct rtslot* s, uint32_t skip, uint32_t keep, uint32_t* channel, int32_t* reason) {
    uint32_t leave = 0, join = 0, i;
    const uint32_t now_on = s->present & ~s->real;
    /* A channel due to be told again is told "connected" once more; one
     * that left before that is told it's gone (it still counts as told). */
    /* A retell the game has heard since it came due (a read in between)
     * is dropped, not told (CodeRabbit, fork #24); a first "connected"
     * never waits on `heard`. */
    join = now_on & (~s->told | (s->retell & ~s->heard)) & ~skip;
    s->retell &= ~s->heard;
    leave = s->told & ~now_on & ~s->real & ~skip & ~keep;
    s->retell &= now_on;
    for (i = 0; i < RTSLOT_SLOTS; ++i) {
        const uint32_t bit = 1u << i;
        if (!((join | leave) & bit)) continue;
        *channel = i;
        *reason = (join & bit) ? 0 : -1;
        if (join & bit) {
            if ((s->told & bit) && (s->retell & bit)) {
                s->retelling |= bit;
            } else {
                s->retelling &= ~bit;
            }
            s->told |= bit;
            s->retell &= ~bit;
            /* A new "connected": only a read after it says the game heard
             * it (a WPADRead before the callback was told doesn't). */
            s->heard &= ~bit;
        } else {
            s->told &= ~bit;
        }
        return 1;
    }
    return 0;
}

void rtslot_kpad_read(struct rtslot* s, uint32_t channel, int32_t result, int32_t error, uint32_t now) {
    uint32_t bit;
    if (channel >= RTSLOT_SLOTS) return;
    bit = 1u << channel;
    if (result > 0) {
        s->empty_since[channel] = 0;
        s->empty_reads[channel] = 0;
        rtslot_probed(s, channel, 0);
    } else if (error == -1) {
        s->empty_since[channel] = 0;
        s->empty_reads[channel] = 0;
        rtslot_probed(s, channel, -1);
    } else if (error == RTSLOT_NO_ERROR && (s->real & bit)) {
        /* A read with no error output can't say "no controller": a real
         * controller that brings no samples for a while (and many reads in
         * a row, so a pause in the game's reading doesn't count) has left. */
        /* Reads that keep coming: a pause longer than `grace` between two
         * empty ones starts the count over (a burst, a pause and one more
         * read isn't a controller gone; CodeRabbit on #609). */
        if (s->empty_since[channel] != 0 && now - s->empty_last[channel] > s->grace)
            s->empty_since[channel] = 0;
        /* The tick itself (valid while a run is counted, empty_since not
         * 0), and the gap from it as it is (not rtslot_elapsed, which drops
         * a tagged tick's low bit), so a gap of exactly `grace` keeps the
         * run and one tick more doesn't, from odd ticks too (CodeRabbit,
         * fork #22). */
        s->empty_last[channel] = now;
        if (s->empty_since[channel] == 0) {
            s->empty_since[channel] = now | 1u;
            s->empty_reads[channel] = 1;
        } else if (++s->empty_reads[channel] >= RTSLOT_EMPTY_READS &&
                   rtslot_elapsed(now, s->empty_since[channel]) >= s->grace) {
            s->empty_since[channel] = 0;
            s->empty_reads[channel] = 0;
            rtslot_probed(s, channel, -1);
        }
    }
}

void rtslot_still_told(struct rtslot* s, uint32_t channel) {
    if (channel < RTSLOT_SLOTS) s->told |= 1u << channel;
}

void rtslot_not_told(struct rtslot* s, uint32_t channel) {
    if (channel < RTSLOT_SLOTS) s->told &= ~(1u << channel);
}

void rtslot_heard(struct rtslot* s, uint32_t channel) {
    if (channel < RTSLOT_SLOTS) s->heard |= 1u << channel;
}

void rtslot_retell(struct rtslot* s, uint32_t now) {
    uint32_t i;
    if (s->retell_ticks == 0) return;
    for (i = 0; i < RTSLOT_SLOTS; ++i) {
        const uint32_t bit = 1u << i;
        if (!rtslot_on(s, i)) {
            /* Gone (or a real controller's): the next controller starts afresh. */
            s->heard &= ~bit;
            s->retell &= ~bit;
            s->told_at[i] = 0;
            s->retells[i] = 0;
            continue;
        }
        if (!(s->told & bit) || (s->heard & bit) || (s->retell & bit)) continue;  /* still to tell, heard, or due */
        if (s->told_at[i] == 0) {
            s->told_at[i] = now | 1u;
            continue;
        }
        if (rtslot_elapsed(now, s->told_at[i]) < s->retell_ticks || s->retells[i] >= RTSLOT_RETELLS) continue;
        s->retell |= bit;
        s->told_at[i] = 0;
        ++s->retells[i];
    }
}

enum rtslot_owner rtslot_owner(const struct rtslot* s, uint32_t slot, uint32_t home) {
    uint32_t bit;
    if (slot >= RTSLOT_SLOTS) return RTSLOT_NOBODY;
    bit = 1u << slot;
    if (s->real & bit) return RTSLOT_REAL;
    if (slot == home) return RTSLOT_HOME;
    if (s->present & bit) return RTSLOT_STANDIN;
    return RTSLOT_NOBODY;
}

uint32_t rtslot_standin_slots(const struct rtslot* s) { return s->present & ~s->real; }

int rtslot_next_tell(struct rtslot* s, uint32_t home, int remote_shapes, uint32_t skip, uint32_t* slot,
                     int32_t* reason) {
    const uint32_t keep = home < RTSLOT_SLOTS ? 1u << home : 0u;
    /* A HOME Menu stand-in holding the slot in another shape: the permanent
     * stand-in's "connected" there waits until it ends (the "gone" for the
     * HOME stand-in's own shape is told first, by its end). */
    const uint32_t held = remote_shapes && keep != 0 && !rtslot_home_keeps_shape(s, home) ? keep : 0u;
    return rtslot_next_change(s, skip | held, keep, slot, reason);
}

enum rtslot_after rtslot_told(struct rtslot* s, uint32_t slot, int32_t reason, int delivered) {
    const uint32_t bit = slot < RTSLOT_SLOTS ? 1u << slot : 0u;
    int retold;
    if (slot >= RTSLOT_SLOTS) return RTSLOT_AFTER_NOTHING;
    retold = reason == 0 && (s->retelling & bit) != 0;
    s->retelling &= ~bit;
    if (!delivered) {
        /* Still to tell, at the next pass. A retell keeps the first,
         * delivered "connected" (a "gone" is still owed if the controller
         * leaves) and stays due. */
        if (retold) {
            s->retell |= bit;
        } else if (reason == 0) {
            rtslot_not_told(s, slot);
        } else {
            rtslot_still_told(s, slot);
        }
        return RTSLOT_AFTER_NOTHING;
    }
    /* The attachment only for an announcement that still stands: a probe
     * during the callback may have found a real Wii Remote, and a later
     * one its leaving, which unannounces the slot (CodeRabbit CLI). */
    if (reason == 0) return rtslot_on(s, slot) && (s->told & bit) ? RTSLOT_AFTER_EXTENSION : RTSLOT_AFTER_NOTHING;
    /* A real controller that came while "gone" was told: its own "connected"
     * may have come first, so the game hears last that one is there. */
    if ((s->real >> slot) & 1u) return RTSLOT_AFTER_CONNECTED;
    return RTSLOT_AFTER_NOTHING;
}

int rtslot_wpad_read(struct rtslot* s, uint32_t slot, int32_t error, int blank) {
    if (slot >= RTSLOT_SLOTS) return 0;
    if (error == 0) {
        /* A real Wii Remote's report: the stand-in steps aside, as when
         * WPADProbe finds one. Not a blank report on a slot no real one is
         * known on: a WPAD whose slot never had one copies its untouched
         * entry, error 0 (Mario Strikers Charged), and no real Wii Remote's
         * report is blank (its accelerometer never reads 0, 0, 0). */
        if (!blank || ((s->real >> slot) & 1u)) {
            rtslot_probed(s, slot, 0);
            return 1;
        }
    } else if (error == -1) {
        /* "No controller": a real Wii Remote that was there has left, which
         * a game reading only WPAD learns no other way; the stand-in can
         * come back. */
        rtslot_probed(s, slot, -1);
    }
    return 0;
}

uint32_t rtslot_recheck_begin(const struct rtslot* s, uint32_t slot) { return rtslot_probe_count(s, slot); }

void rtslot_rechecked(struct rtslot* s, uint32_t slot, int32_t result, uint32_t begun) {
    if (rtslot_probe_count(s, slot) == begun) rtslot_probed(s, slot, result);
}

uint32_t rtslot_home_announced(const struct rtslot* s, uint32_t home, int remote_shapes) {
    uint32_t covered;
    if (home >= RTSLOT_SLOTS) return RTSLOT_NO_SLOT;
    covered = ((rtslot_standin_slots(s) | s->told) >> home) & 1u;
    /* A real Wii Remote there: its library tells the game of it
     * (CodeRabbit, fork #22). */
    if ((s->real >> home) & 1u) return RTSLOT_NO_SLOT;
    if (covered && (!remote_shapes || rtslot_home_keeps_shape(s, home))) return RTSLOT_NO_SLOT;
    return home;
}

int rtslot_home_may_leave(const struct rtslot* s, uint32_t slot) {
    return slot >= RTSLOT_SLOTS || !(((s->real | s->told) >> slot) & 1u);
}

int rtslot_tell_busy(const struct rtslot* s) { return s->telling != 0; }
void rtslot_tell_take(struct rtslot* s) { s->telling += 1; }
void rtslot_tell_give(struct rtslot* s) { s->telling -= 1; }

void rtslot_corrected(struct rtslot* s, uint32_t slot) {
    if (slot >= RTSLOT_SLOTS) return;
    /* The game's last word for the slot is now "connected": with the real
     * controller gone, that's told, so "gone" follows if nothing stands in
     * there by the next pass, and nothing does if a GameCube controller is
     * there (CodeRabbit CLI). */
    if (!((s->real >> slot) & 1u)) s->told |= 1u << slot;
}

/* --- Slots RiftWii reads itself (rtslot.h; #658). */

int rtslot_classic_hidden(uint32_t playing, uint32_t present, uint32_t slot, int reads, int gamecube_form,
                          int home_on) {
    if (slot >= RTSLOT_SLOTS || !reads) return 0;
    if (gamecube_form) return ((playing >> slot) & 1u) != 0 && home_on != 0;
    /* The Wii Remote choices: wherever a Classic Controller is, the game is
     * shown stand-ins only, the HOME Menu's time included (its HOME is its
     * stand-in's), and none on a number nobody plays as. */
    return (((playing | present) >> slot) & 1u) != 0;
}

uint32_t rtslot_classic_format(uint32_t format) {
    if (format >= RTSLOT_FORMAT_CLASSIC) return RTSLOT_NO_FORMAT;
    return RTSLOT_FORMAT_CLASSIC + format % 3u;
}


/* Whether `format` is a Classic Controller's (6 to 8). */
static int rtslot_is_classic(uint32_t format) {
    return format >= RTSLOT_FORMAT_CLASSIC && format <= RTSLOT_FORMAT_KNOWN_LAST;
}

/* Whether the slot reports in a Classic Controller's format the game didn't
 * have WPAD take for itself: RiftWii's, whoever's call set it. */
static int rtslot_ours(const struct rtslot_wpad* s, uint32_t slot) {
    return rtslot_is_classic(s->format[slot]) && s->format[slot] != s->game[slot];
}

/* Whether the slot may report in a Classic Controller's format of
 * RiftWii's: it does, or what it reports in isn't known (the game's reads
 * stay bounded until it is). */
static int rtslot_maybe_ours(const struct rtslot_wpad* s, uint32_t slot) {
    return rtslot_ours(s, slot) || s->format[slot] == RTSLOT_FORMAT_UNKNOWN;
}

uint32_t rtslot_game_asks(struct rtslot_wpad* s, uint32_t slot, uint32_t format, int classic) {
    uint32_t mine;
    if (slot >= RTSLOT_SLOTS) return format;
    /* An ask of RiftWii's under way may reach WPAD before or after this
     * call: whichever does last is what the slot reports in, so its result
     * leaves that unknown (rtslot_own_format_result; CodeRabbit CLI on
     * #670). */
    if (s->busy & (1u << slot)) s->overtaken |= 1u << slot;
    /* The bound is the smallest of the calls under way: an older smaller
     * one may still be taken after this one (CodeRabbit on fork #30). A
     * later device's (size unknown) gives way to a known one. */
    if (s->pending[slot] == 0 || s->asking[slot] > RTSLOT_FORMAT_KNOWN_LAST ||
        (format <= RTSLOT_FORMAT_KNOWN_LAST && format < s->asking[slot]))
        s->asking[slot] = (uint8_t)format;
    if (s->pending[slot] < 0xFFu) ++s->pending[slot];
    mine = rtslot_classic_format(format);
    if (classic && mine != RTSLOT_NO_FORMAT) format = mine;
    return format;
}

void rtslot_game_format_result(struct rtslot_wpad* s, uint32_t slot, uint32_t game, uint32_t asked, int32_t result,
                               uint32_t now) {
    uint32_t bit;
    if (slot >= RTSLOT_SLOTS) return;
    bit = 1u << slot;
    if (s->pending[slot] > 0) --s->pending[slot];
    if (result == 0) {
        /* Where RiftWii's own ask was taken while this call was under way,
         * either may have reached WPAD last: not known (CodeRabbit CLI on
         * #670). */
        const int unsure = (s->overtaken & bit) && !(s->busy & bit);
        s->format[slot] = unsure ? RTSLOT_FORMAT_UNKNOWN : (uint8_t)asked;
        if (unsure) s->restore |= bit;
        else s->restore &= ~bit;
        s->game[slot] = (uint8_t)game;
        /* A Classic Controller's just taken: a KPAD sample from before the
         * switch doesn't undo it (rtslot_format_seen). */
        if (rtslot_is_classic(asked)) s->asked[slot] = now | 1u;
    }
    /* The last call under way has come back, taken or refused: the game's
     * reads are bounded by what WPAD took for it alone again (CodeRabbit
     * CLI). */
    if (s->pending[slot] == 0) {
        s->asking[slot] = s->game[slot];
        /* Both sides back: nothing overlaps any more. */
        if (!(s->busy & bit)) s->overtaken &= ~bit;
    }
}

void rtslot_game_format_shown(struct rtslot_wpad* s, uint32_t slot, uint32_t game) {
    if (slot >= RTSLOT_SLOTS) return;
    s->game[slot] = (uint8_t)game;
    if (s->pending[slot] == 0) s->asking[slot] = s->game[slot];
}

void rtslot_own_format_result(struct rtslot_wpad* s, uint32_t slot, uint32_t ask, int32_t result) {
    uint32_t bit;
    int overtaken;
    if (slot >= RTSLOT_SLOTS) return;
    bit = 1u << slot;
    overtaken = (s->overtaken & bit) != 0;
    s->busy &= ~bit;
    /* Taken with a call of the game's still under way: that call's result
     * can't tell what reached WPAD last either (rtslot_game_format_result),
     * until it's back. */
    if (result != 0 || s->pending[slot] == 0) s->overtaken &= ~bit;
    if (result == 0) {
        /* Taken; but where a call of the game's ran meanwhile, either may
         * have reached WPAD last. */
        s->format[slot] = overtaken ? RTSLOT_FORMAT_UNKNOWN : (uint8_t)ask;
        if (overtaken) s->restore |= bit;
        else if (ask == s->game[slot]) s->restore &= ~bit;
    }
    else if (result == RTSLOT_WPAD_NO_CONTROLLER)
        /* No Wii Remote there: one put back on may come back in any
         * format until the game's is taken again (CodeRabbit CLI on
         * #670). */
        s->format[slot] = RTSLOT_FORMAT_UNKNOWN;
    /* Refused (busy): the slot reports in what it did, and the next
     * reconcile asks again. */
}

void rtslot_format_seen(struct rtslot_wpad* s, uint32_t slot, uint32_t format, uint32_t interval, uint32_t now) {
    if (slot >= RTSLOT_SLOTS) return;
    if (format < RTSLOT_FORMAT_CLASSIC && s->format[slot] >= RTSLOT_FORMAT_CLASSIC && s->asked[slot] != 0 &&
        rtslot_elapsed(now, s->asked[slot]) < interval)
        return;
    s->format[slot] = (uint8_t)format;
    /* The game's own seen: nothing owed any more; another leaves the
     * game's to be asked for again (a Classic Controller's is RiftWii's
     * anyway, rtslot_wanted_format). */
    if (format == s->game[slot]) s->restore &= ~(1u << slot);
}

void rtslot_classic_gone(struct rtslot_wpad* s, uint32_t slot) {
    if (slot >= RTSLOT_SLOTS || !rtslot_ours(s, slot)) return;
    /* Put back on, it may come back in WPAD's first format, and a read
     * through WPADRead never shows the format: not known, so the next poll
     * asks for what the slot should be either way (the game's back, or the
     * Classic Controller's again). */
    s->format[slot] = RTSLOT_FORMAT_UNKNOWN;
}

uint32_t rtslot_wanted_format(const struct rtslot_wpad* s, uint32_t slot, int classic) {
    uint32_t game, mine;
    if (slot >= RTSLOT_SLOTS) return RTSLOT_NO_FORMAT;
    game = s->game[slot];
    if (classic) {
        /* The game's own with the Classic Controller's data: one of its own
         * stays, and a later device's isn't changed. */
        mine = rtslot_classic_format(game);
        return mine != RTSLOT_NO_FORMAT ? mine : game;
    }
    /* No Classic Controller of RiftWii's there (none, taken off, or the
     * game's own): a format of RiftWii's, or one not known, goes back to
     * the game's; any other stays as it is. */
    return rtslot_maybe_ours(s, slot) || ((s->restore >> slot) & 1u) ? game : s->format[slot];
}

uint32_t rtslot_reconcile(struct rtslot_wpad* s, uint32_t slot, int classic, int hold, uint32_t interval,
                          uint32_t now) {
    uint32_t bit, want;
    if (slot >= RTSLOT_SLOTS || hold) return RTSLOT_NO_FORMAT;
    bit = 1u << slot;
    /* One call at a time on a slot: the game's, or RiftWii's own. */
    if ((s->busy & bit) || s->pending[slot] != 0) return RTSLOT_NO_FORMAT;
    want = rtslot_wanted_format(s, slot, classic);
    if (want == RTSLOT_NO_FORMAT || want == s->format[slot]) return RTSLOT_NO_FORMAT;
    if (s->asked[slot] != 0 && rtslot_elapsed(now, s->asked[slot]) < interval) return RTSLOT_NO_FORMAT;
    s->asked[slot] = now | 1u;
    s->busy |= bit;
    return want;
}

uint32_t rtslot_game_bytes(const struct rtslot_wpad* s, uint32_t slot) {
    uint32_t game, asking;
    if (slot >= RTSLOT_SLOTS) return 0;
    game = s->game[slot];
    asking = s->asking[slot];
    if (game > RTSLOT_FORMAT_KNOWN_LAST) game = asking;
    if (asking > RTSLOT_FORMAT_KNOWN_LAST) asking = game;
    if (game > RTSLOT_FORMAT_KNOWN_LAST) return 0;
    if (asking < game) game = asking;
    return game < RTSLOT_FORMAT_NUNCHUK    ? RTSLOT_REPORT_CORE
           : game < RTSLOT_FORMAT_CLASSIC ? RTSLOT_REPORT_NUNCHUK
                                          : RTSLOT_REPORT_CLASSIC;
}

enum rtslot_read rtslot_game_read(const struct rtslot_wpad* s, uint32_t slot, int empty, int present, int plays,
                                  uint32_t* bytes) {
    uint32_t n;
    if (slot >= RTSLOT_SLOTS) return RTSLOT_READ_GAMES;
    if (empty) return RTSLOT_READ_EMPTY;
    /* A slot with no Classic Controller and the game's own format is read
     * through RiftWii's buffer too, within that format's size: RiftWii may
     * ask for a Classic Controller's between this answer and WPAD's copy
     * (CodeRabbit on #670). Only a later device's format, which RiftWii
     * never changes, leaves the original as it is. */
    n = rtslot_game_bytes(s, slot);
    if (n == 0) return RTSLOT_READ_GAMES;
    *bytes = n;
    return rtslot_maybe_ours(s, slot) || (present && plays) ? RTSLOT_READ_AS_REMOTE : RTSLOT_READ_COPY;
}

int rtslot_keeps_read(const struct rtslot_wpad* s, uint32_t slot, int hidden) {
    if (hidden) return 1;
    return slot < RTSLOT_SLOTS && rtslot_maybe_ours(s, slot);
}
