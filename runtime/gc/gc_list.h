/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Where the graphics chip stands in a GameCube game's command list, for the
 * save states (docs/SAVESTATES.md). The chip takes the list 32 bytes at a
 * time, whatever the commands' lengths: a game that reads its controllers
 * while it draws (Custom Robo) leaves it with the first part of a command. A
 * state goes into a chip that has been reset, which would take the rest of
 * that command for new ones, so it has to know what was taken.
 *
 * Nothing in the list marks where a command starts. So the list is read from
 * a recognizable mark, command by command: the end of a
 * picture (GXSetDrawDone, GXDrawDone), a counted place in it (GXSetDrawSync),
 * or its copy to the screen (GXCopyDisp).
 *
 * Plain C with no hardware in it: tests/gcstate_tests.cpp runs it too. */
#ifndef RIFTWII_GC_LIST_H
#define RIFTWII_GC_LIST_H

#include <stdint.h>

#define GC_LIST_NOTHING 0x00u
#define GC_LIST_CP 0x08u          /* a register of how vertices look: number, word */
#define GC_LIST_XF 0x10u          /* count - 1 and place, words */
#define GC_LIST_XF_INDEXED 0x20u  /* also 0x28, 0x30, 0x38: a word */
#define GC_LIST_CALL 0x40u        /* another list: address, bytes */
#define GC_LIST_METRICS 0x44u
#define GC_LIST_VERTEX_CACHE 0x48u
#define GC_LIST_BP 0x61u          /* a register in the top byte of a word */
#define GC_LIST_DRAW 0x80u        /* to 0xBF: the format in the low bits, a count, the vertices */
#define GC_LIST_DRAW_HEADER 3u
#define GC_LIST_MARK_BYTES 10u    /* the longest mark */
#define GC_LIST_MARKS_TRIED 16u
/* Commands looked at in all, some 50 ms of the console's time: a long list
 * that is called again and again must not hold the game for seconds. */
#define GC_LIST_COMMANDS_MAX 0x40000u

/* What a vertex is made of: which parts (two words), and for each of eight
 * formats three words of how large they are. */
#define GC_LIST_SHAPE_WORDS 26u
struct gc_list_shape {
    uint32_t known;  /* a bit for each word that the list has set */
    uint32_t word[GC_LIST_SHAPE_WORDS];
};

/* A piece of a ring of `bytes` at `base`, from `start` on. */
struct gc_list_piece {
    const uint8_t* base;
    uint32_t bytes;
    uint32_t start;
    uint32_t count;
};

struct gc_list_place {
    uint32_t taken;     /* bytes of an unfinished command, 0 between two */
    uint32_t drawing;   /* 1: it is a drawing of vertices that look like: */
    uint32_t shape[5];  /* the CP registers 0x50, 0x60, and 0x70, 0x80, 0x90 of its format */
    uint32_t known;     /* a bit for each of the five that the list has told */
};

static uint8_t gc_list_byte(const struct gc_list_piece* piece, uint32_t at) {
    at += piece->start;
    return piece->base[at >= piece->bytes ? at - piece->bytes : at];
}

static uint32_t gc_list_number(const struct gc_list_piece* piece, uint32_t at, uint32_t bytes) {
    uint32_t value = 0;
    uint32_t i;
    for (i = 0; i < bytes; ++i) value = value << 8 | gc_list_byte(piece, at + i);
    return value;
}

/* The CP register's place in a shape, GC_LIST_SHAPE_WORDS for another one. */
static uint32_t gc_list_shape_place(uint32_t reg) {
    if (reg == 0x50u) return 0;
    if (reg == 0x60u) return 1;
    if (reg >= 0x70u && reg < 0x98u && (reg & 8u) == 0) return 2u + ((reg >> 4) - 7u) * 8u + (reg & 7u);
    return GC_LIST_SHAPE_WORDS;
}

/* A part of a vertex: not there, in the list itself, or as a number of one
 * or two bytes for an array elsewhere. */
static uint32_t gc_list_part(uint32_t kind, uint32_t direct_bytes, uint32_t numbers) {
    if (kind == 0) return 0;
    return kind == 1u ? direct_bytes : (kind - 1u) * numbers;
}

/* Bytes, half-words or floats. */
static uint32_t gc_list_component(uint32_t format) {
    format &= 7u;
    return format < 2u ? 1u : format < 4u ? 2u : 4u;
}

static uint32_t gc_list_color(uint32_t format) {
    return (0x432432u >> (4u * (format & 7u))) & 0xFu;  /* 565, 888, 888x, 4444, 6666, 8888 */
}

static uint32_t gc_list_texture(uint32_t kind, uint32_t format) {
    return gc_list_part(kind & 3u, ((format & 1u) + 1u) * gc_list_component(format >> 1), 1);
}

/* The words of a shape that a vertex in `format` depends on: the parts, and
 * the sizes of those that are in the list itself. */
static uint32_t gc_list_needed(const struct gc_list_shape* shape, uint32_t format) {
    const uint32_t parts = shape->word[0];
    /* A part's two bits are 1 when it is in the list: the low bit alone. */
    const uint32_t textures_direct = shape->word[1] & ~(shape->word[1] >> 1) & 0x5555u;
    const uint32_t others_direct = (parts >> 9) & ~(parts >> 10) & 0x55u;
    uint32_t needed = 3u;
    /* Normals told by number may take three of them. */
    if (others_direct != 0 || (parts & 0x1800u) != 0 || (textures_direct & 1u) != 0) needed |= 1u << (2u + format);
    if ((textures_direct & 0x154u) != 0) needed |= 1u << (10u + format);
    if ((textures_direct & 0x5400u) != 0) needed |= 1u << (18u + format);
    return needed;
}

/* The bytes of a vertex in `format`; 0 when the list has not told. */
static uint32_t gc_list_vertex(const struct gc_list_shape* shape, uint32_t format) {
    const uint32_t needed = gc_list_needed(shape, format);
    const uint32_t parts = shape->word[0];
    const uint32_t textures = shape->word[1];
    const uint32_t a = shape->word[2u + format];
    const uint32_t b = shape->word[10u + format];
    const uint32_t c = shape->word[18u + format];
    const uint32_t tangents = (a >> 9) & 1u;  /* normals with two more vectors each */
    uint32_t bytes = 0;
    uint32_t i;
    if ((shape->known & needed) != needed) return 0;
    for (i = 0; i < 9u; ++i) bytes += (parts >> i) & 1u;  /* numbers of matrices */
    bytes += gc_list_part((parts >> 9) & 3u, ((a & 1u) + 2u) * gc_list_component(a >> 1), 1);
    bytes += gc_list_part((parts >> 11) & 3u, (tangents ? 9u : 3u) * gc_list_component(a >> 10),
                          tangents && (a >> 31) != 0 ? 3u : 1u);
    bytes += gc_list_part((parts >> 13) & 3u, gc_list_color(a >> 14), 1);
    bytes += gc_list_part((parts >> 15) & 3u, gc_list_color(a >> 18), 1);
    bytes += gc_list_texture(textures, a >> 21);
    bytes += gc_list_texture(textures >> 2, b);
    bytes += gc_list_texture(textures >> 4, b >> 9);
    bytes += gc_list_texture(textures >> 6, b >> 18);
    bytes += gc_list_texture(textures >> 8, b >> 27);
    bytes += gc_list_texture(textures >> 10, c >> 5);
    bytes += gc_list_texture(textures >> 12, c >> 14);
    bytes += gc_list_texture(textures >> 14, c >> 23);
    return bytes;
}

/* The bytes of the command at `at`, as far as `left` bytes tell; 0: not a
 * command, or a drawing whose vertices are not known. */
static uint32_t gc_list_command(const struct gc_list_piece* piece, uint32_t at, uint32_t left,
                                const struct gc_list_shape* shape) {
    const uint32_t command = gc_list_byte(piece, at);
    uint32_t vertex;
    if (command == GC_LIST_NOTHING || command == GC_LIST_METRICS || command == GC_LIST_VERTEX_CACHE) return 1;
    if (command == GC_LIST_CP) return 6;
    if (command == GC_LIST_BP) return 5;
    if (command == GC_LIST_CALL) return 9;
    if (command >= GC_LIST_XF_INDEXED && command < GC_LIST_CALL && (command & 7u) == 0) return 5;
    if (command == GC_LIST_XF) return left < 3u ? 5u : 5u + 4u * ((gc_list_number(piece, at + 1u, 2) & 0xFu) + 1u);
    if (command < GC_LIST_DRAW || command >= 0xC0u) return 0;
    vertex = gc_list_vertex(shape, command & 7u);
    if (vertex == 0) return 0;
    if (left < GC_LIST_DRAW_HEADER) return GC_LIST_DRAW_HEADER;
    return GC_LIST_DRAW_HEADER + vertex * gc_list_number(piece, at + 1u, 2);
}

/* Command by command to the end of `piece`. 0: lost, or `commands_left` ran
 * out. The lists it calls are in `memory`; they may tell how vertices look,
 * too. */
static int gc_list_walk(const struct gc_list_piece* piece, uint32_t at, struct gc_list_shape* shape,
                        const uint8_t* memory, uint32_t memory_bytes, uint32_t* commands_left,
                        struct gc_list_place* place) {
    while (at < piece->count) {
        const uint32_t left = piece->count - at;
        const uint32_t command = gc_list_byte(piece, at);
        const uint32_t bytes = gc_list_command(piece, at, left, shape);
        uint32_t i;
        if (bytes == 0 || *commands_left == 0) return 0;
        --*commands_left;
        if (bytes > left || (command >= GC_LIST_DRAW && left < GC_LIST_DRAW_HEADER)) {
            place->taken = left;
            place->drawing = command >= GC_LIST_DRAW;
            place->known = 0;
            for (i = 0; i < 5u; ++i) {
                const uint32_t word = i < 2u ? i : 2u + (i - 2u) * 8u + (command & 7u);
                place->shape[i] = shape->word[word];
                place->known |= (shape->known >> word & 1u) << i;
            }
            return 1;
        }
        if (command == GC_LIST_CP) {
            const uint32_t word = gc_list_shape_place(gc_list_byte(piece, at + 1u));
            if (word < GC_LIST_SHAPE_WORDS) {
                shape->word[word] = gc_list_number(piece, at + 2u, 4);
                shape->known |= 1u << word;
            }
        }
        if (command == GC_LIST_CALL && memory != 0) {
            const uint32_t address = gc_list_number(piece, at + 1u, 4) & 0x1FFFFFFFu;
            const uint32_t length = gc_list_number(piece, at + 5u, 4);
            if (address < memory_bytes && length <= memory_bytes - address) {
                struct gc_list_piece called;
                called.base = memory + address;
                called.bytes = length;
                called.start = 0;
                called.count = length;
                /* A list calls no other one. */
                if (!gc_list_walk(&called, 0, shape, 0, 0, commands_left, place)) return 0;
            }
        }
        at += bytes;
    }
    place->taken = 0;
    place->drawing = 0;
    return 1;
}

/* 61 45 00 00 02, the end of a picture; 61 48 00 and a number, 61 47 00 and
 * the same number, a counted place; or 61 4B and an address, 61 52 00 with
 * the bit for the screen, a picture's copy to it (Metroid Prime has only
 * those). */
static int gc_list_is_mark(const struct gc_list_piece* piece, uint32_t at, uint32_t left) {
    uint32_t reg;
    uint32_t next;
    if (left < 5u || gc_list_byte(piece, at) != GC_LIST_BP) return 0;
    reg = gc_list_number(piece, at + 1u, 4);
    if (reg == 0x45000002u) return 1;
    if (left < GC_LIST_MARK_BYTES || gc_list_byte(piece, at + 5u) != GC_LIST_BP) return 0;
    next = gc_list_number(piece, at + 6u, 4);
    if ((reg >> 16) == 0x4800u) return next == (0x47000000u | (reg & 0xFFFFu));
    return (reg >> 24) == 0x4Bu && (next >> 16) == 0x5200u && (next & 0x4000u) != 0;
}

static int gc_list_from_mark(const struct gc_list_piece* piece, uint32_t at, const uint8_t* memory,
                             uint32_t memory_bytes, uint32_t* commands_left, struct gc_list_place* place) {
    struct gc_list_shape shape;
    uint32_t i;
    shape.known = 0;
    for (i = 0; i < GC_LIST_SHAPE_WORDS; ++i) shape.word[i] = 0;
    return gc_list_walk(piece, at, &shape, memory, memory_bytes, commands_left, place);
}

/* A mark can be data in an XF load or a drawing. Stop each older walk
 * just before the match: an unfinished command there covers the match.
 * The nearest older mark that can reach it decides. A lost walk tells
 * nothing. Keep the original answer if none can tell.
 * The caller shares its command budget with these walks. */
static int gc_list_in_data(struct gc_list_piece piece, uint32_t mark, const uint8_t* memory,
                           uint32_t memory_bytes, uint32_t* commands_left) {
    uint32_t at = mark;
    uint32_t tried = 0;
    piece.count = mark;
    while (at != 0 && tried < GC_LIST_MARKS_TRIED && *commands_left != 0) {
        struct gc_list_place end;
        --at;
        if (!gc_list_is_mark(&piece, at, mark - at)) continue;
        ++tried;
        if (gc_list_from_mark(&piece, at, memory, memory_bytes, commands_left, &end))
            return end.taken != 0;
    }
    return 0;
}

/* Where a chip stands that has taken the ring's bytes up to `read` and that
 * the CPU has written up to `write`. 1: `place` tells. The vertices of a
 * drawing may look as a picture before told, so older marks are tried too. */
static inline int gc_list_find_place(const uint8_t* ring, uint32_t ring_bytes, uint32_t read, uint32_t write,
                              const uint8_t* memory, uint32_t memory_bytes, struct gc_list_place* place) {
    const uint32_t ahead = write >= read ? write - read : write + ring_bytes - read;
    struct gc_list_piece all;
    uint32_t at;
    uint32_t tried = 0;
    uint32_t commands_left = GC_LIST_COMMANDS_MAX;
    if (ring_bytes == 0 || read >= ring_bytes || write >= ring_bytes) return 0;
    all.base = ring;
    all.bytes = ring_bytes;
    all.start = write;
    all.count = ring_bytes - ahead;
    for (at = all.count; at-- != 0 && tried < GC_LIST_MARKS_TRIED;) {
        if (!gc_list_is_mark(&all, at, all.count - at)) continue;
        ++tried;
        if (gc_list_from_mark(&all, at, memory, memory_bytes, &commands_left, place) &&
            !gc_list_in_data(all, at, memory, memory_bytes, &commands_left))
            return 1;
    }
    return 0;
}

/* 1: since the last picture went to the screen, and the chip's own memory
 * was emptied with it, the chip has drawn nothing. Then nothing of the game
 * is only in there: Super Mario Sunshine paints its goop there, a part at a
 * time, and copies it back, all within a picture. */
#define GC_LIST_TO_SCREEN 0x4000u  /* of BP register 0x52, a copy: not into a texture */
#define GC_LIST_AND_EMPTY 0x0800u
#define GC_LIST_BETWEEN_MAX 0x2000u  /* how far back that copy may be */
/* gc_list_at_rest's answer when the chip has also taken its last command
 * to the end, and not only the first bytes of it. */
#define GC_LIST_WHOLE 2

/* `drawn`: the end of a picture (GXSetDrawDone) will do as well, if nothing
 * was drawn after it. The finished picture is then still in the chip. */
static inline int gc_list_at_rest(const uint8_t* ring, uint32_t ring_bytes, uint32_t read, int drawn) {
    const uint32_t mark_bytes = drawn ? 5u : GC_LIST_MARK_BYTES;
    struct gc_list_piece piece;
    struct gc_list_shape shape;
    uint32_t at;
    uint32_t i;
    uint32_t commands_left = GC_LIST_BETWEEN_MAX;
    if (ring_bytes == 0 || read >= ring_bytes) return 0;
    piece.base = ring;
    piece.bytes = ring_bytes;
    piece.count = ring_bytes < GC_LIST_BETWEEN_MAX ? ring_bytes : GC_LIST_BETWEEN_MAX;
    piece.start = read >= piece.count ? read - piece.count : read + ring_bytes - piece.count;
    shape.known = 0;
    for (i = 0; i < GC_LIST_SHAPE_WORDS; ++i) shape.word[i] = 0;
    for (at = piece.count; at-- != 0;) {
        const uint32_t left = piece.count - at;
        if (left < mark_bytes || !gc_list_is_mark(&piece, at, left)) continue;
        if (drawn) {
            if (gc_list_number(&piece, at + 1u, 4) != 0x45000002u) continue;
        } else {
            const uint32_t copy = gc_list_number(&piece, at + 6u, 4);
            if ((copy >> 24) != 0x52u || gc_list_byte(&piece, at + 5u) != GC_LIST_BP) continue;
            if ((copy & GC_LIST_TO_SCREEN) == 0 || (copy & GC_LIST_AND_EMPTY) == 0) return 0;
        }
        if (gc_list_in_data(piece, at, 0, 0, &commands_left)) return 0;
        at += mark_bytes;
        while (at < piece.count) {
            const uint32_t command = gc_list_byte(&piece, at);
            const uint32_t bytes = gc_list_command(&piece, at, piece.count - at, &shape);
            if (bytes == 0 || command == GC_LIST_CALL || command >= GC_LIST_DRAW) return 0;
            if (command == GC_LIST_BP && gc_list_byte(&piece, at + 1u) == 0x52u) return 0;
            at += bytes;
        }
        return at == piece.count ? GC_LIST_WHOLE : 1;
    }
    return 0;
}

static inline int gc_list_between_pictures(const uint8_t* ring, uint32_t ring_bytes, uint32_t read) {
    return gc_list_at_rest(ring, ring_bytes, read, 0);
}

#endif
