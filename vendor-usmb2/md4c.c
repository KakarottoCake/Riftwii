/* From RFC1320 */

/* MD4C.C - RSA Data Security, Inc., MD4 message-digest algorithm
 */

/* Copyright (C) 1990-2, RSA Data Security, Inc. All rights reserved.

   License to copy and use this software is granted provided that it
   is identified as the "RSA Data Security, Inc. MD4 Message-Digest
   Algorithm" in all material mentioning or referencing this software
   or this function.

   License is also granted to make and use derivative works provided
   that such works are identified as "derived from the RSA Data
   Security, Inc. MD4 Message-Digest Algorithm" in all material
   mentioning or referencing the derived work.

   RSA Data Security, Inc. makes no representations concerning either
   the merchantability of this software or the suitability of this
   software for any particular purpose. It is provided "as is"
   without express or implied warranty of any kind.

   These notices must be retained in any copies of any part of this
   documentation and/or software.
 */

#ifdef USMB2_FEATURE_NTLM

#include <stdint.h>

#include "md5.h"

/* Modified for size: the three rounds are one loop, as in md5.c, and the
 * buffering, padding and bit count are md5.c's, which MD4 shares.
 */

/* F, G and H are basic MD4 functions.
 */
#define F(x, y, z) (((x) & (y)) | ((~x) & (z)))
#define G(x, y, z) (((x) & (y)) | ((x) & (z)) | ((y) & (z)))
#define H(x, y, z) ((x) ^ (y) ^ (z))

/* ROTATE_LEFT rotates x left n bits.
 */
#define ROTATE_LEFT(x, n) (((x) << (n)) | ((x) >> (32-(n))))

/* Shift amounts, four for each round */
static const unsigned char S[12] = {3, 7, 11, 19,  3, 5, 9, 13,  3, 9, 11, 15};

/* The order round 3 takes the words of the block in */
static const unsigned char R3[16] = {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};

/* MD4 basic transformation. Transforms state based on the block, x, in
 * 32 bit words.
 */
void md4Step(uint32_t *state, uint32_t *x)
{
  uint32_t a = state[0], b = state[1], c = state[2], d = state[3], t;
  unsigned int i, k;

  for (i = 0; i < 48; i++) {
    switch (i >> 4) {
    case 0:
      t = F(b, c, d);
      k = i;
      break;
    case 1:
      t = G(b, c, d) + 0x5a827999;
      k = ((i & 3) << 2) | ((i >> 2) & 3);
      break;
    default:
      t = H(b, c, d) + 0x6ed9eba1;
      k = R3[i & 15];
      break;
    }
    /* a = (a + f(b, c, d) + x[k]) <<< s, then rotate the names a, b, c, d */
    t += a + x[k];
    a = d;
    d = c;
    c = b;
    b = ROTATE_LEFT(t, S[((i >> 2) & 0x0c) | (i & 3)]);
  }

  state[0] += a;
  state[1] += b;
  state[2] += c;
  state[3] += d;
}

#endif /* USMB2_FEATURE_NTLM */
