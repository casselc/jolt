/* jolt_arrays.h: move whole numeric arrays between C memory and jolt's.
 *
 * An array's backing is an fxvector or an flvector: a fixnum per integer and a
 * double per float. host/chez/java/ffi.ss converts an element at a time in
 * Scheme; a C compiler turns these loops into vector instructions, at the
 * baseline of any 64-bit target. A runtime with no jolt launcher, or a 32-bit
 * one, has none of them, and ffi.ss runs its own loops instead.
 *
 * The loops take a block of constant size at a time, which gcc needs to
 * vectorize them at -O2. The caller has checked the range, and keeps each call
 * short: a collection waits for it.
 *
 * Pass jolt_register_natives as Sbuild_heap's custom_init.
 */
#ifndef JOLT_ARRAYS_H
#define JOLT_ARRAYS_H

#include <stdint.h>
#include <string.h>
#include "jolt_zlib.h"

#if UINTPTR_MAX > 0xffffffffu

#define JOLT_A_BLOCK 512
/* C memory at any address, holding any type */
typedef int64_t jolt_a_s64 __attribute__((aligned(1), may_alias));
typedef int32_t jolt_a_s32 __attribute__((aligned(1), may_alias));
typedef int16_t jolt_a_s16 __attribute__((aligned(1), may_alias));
typedef float jolt_a_f32 __attribute__((aligned(1), may_alias));
/* an fxvector's cells: value * 8, as Sfixnum makes them */
typedef int64_t jolt_a_cell __attribute__((may_alias));

#define JOLT_A_CELLS(v, start) ((jolt_a_cell *)&Sfxvector_ref(v, 0) + (start))
#define JOLT_A_DOUBLES(v, start) (&Sflvector_ref(v, 0) + (start))

#define JOLT_A_LOOP(n, body) \
  do { \
    iptr i = 0; \
    for (; i + JOLT_A_BLOCK <= (n); i += JOLT_A_BLOCK) \
      for (int k = 0; k < JOLT_A_BLOCK; k++) { iptr j = i + k; body; } \
    for (; i < (n); i++) { iptr j = i; body; } \
  } while (0)

/* Answers how many elements it stored: fewer than n when a value is not a
   fixnum, stopping before the block that holds it. */
static iptr jolt_a_read_s64(ptr v, iptr start, uptr p, iptr n) {
  jolt_a_cell *restrict d = JOLT_A_CELLS(v, start);
  const jolt_a_s64 *restrict s = (const jolt_a_s64 *)p;
  iptr i = 0;
  while (i < n) {
    iptr m = n - i < JOLT_A_BLOCK ? n - i : JOLT_A_BLOCK;
    uint64_t wide = 0;
    if (m == JOLT_A_BLOCK)
      for (int k = 0; k < JOLT_A_BLOCK; k++) wide |= ((uint64_t)s[i + k] + ((uint64_t)1 << 60)) >> 61;
    else
      for (iptr k = 0; k < m; k++) wide |= ((uint64_t)s[i + k] + ((uint64_t)1 << 60)) >> 61;
    if (wide) return i;
    if (m == JOLT_A_BLOCK)
      for (int k = 0; k < JOLT_A_BLOCK; k++) d[i + k] = (int64_t)((uint64_t)s[i + k] << 3);
    else
      for (iptr k = 0; k < m; k++) d[i + k] = (int64_t)((uint64_t)s[i + k] << 3);
    i += m;
  }
  return n;
}
static iptr jolt_a_read_s32(ptr v, iptr start, uptr p, iptr n) {
  jolt_a_cell *restrict d = JOLT_A_CELLS(v, start);
  const jolt_a_s32 *restrict s = (const jolt_a_s32 *)p;
  JOLT_A_LOOP(n, d[j] = (int64_t)s[j] * 8);
  return n;
}
static iptr jolt_a_read_s16(ptr v, iptr start, uptr p, iptr n) {
  jolt_a_cell *restrict d = JOLT_A_CELLS(v, start);
  const jolt_a_s16 *restrict s = (const jolt_a_s16 *)p;
  JOLT_A_LOOP(n, d[j] = (int64_t)s[j] * 8);
  return n;
}
static iptr jolt_a_read_f32(ptr v, iptr start, uptr p, iptr n) {
  double *restrict d = JOLT_A_DOUBLES(v, start);
  const jolt_a_f32 *restrict s = (const jolt_a_f32 *)p;
  JOLT_A_LOOP(n, d[j] = s[j]);
  return n;
}
static iptr jolt_a_read_f64(ptr v, iptr start, uptr p, iptr n) {
  memcpy(JOLT_A_DOUBLES(v, start), (const void *)p, (size_t)n * 8);
  return n;
}

/* An integer keeps its low bits, as a store of the narrower type does. */
static iptr jolt_a_write_s64(ptr v, iptr start, uptr p, iptr n) {
  const jolt_a_cell *restrict s = JOLT_A_CELLS(v, start);
  jolt_a_s64 *restrict d = (jolt_a_s64 *)p;
  /* no 64-bit arithmetic shift in SSE2: the sign goes back in by hand */
  JOLT_A_LOOP(n, d[j] = (int64_t)((((uint64_t)s[j] >> 3) ^ ((uint64_t)1 << 60)) - ((uint64_t)1 << 60)));
  return n;
}
static iptr jolt_a_write_s32(ptr v, iptr start, uptr p, iptr n) {
  const jolt_a_cell *restrict s = JOLT_A_CELLS(v, start);
  jolt_a_s32 *restrict d = (jolt_a_s32 *)p;
  JOLT_A_LOOP(n, d[j] = (int32_t)(uint32_t)((uint64_t)s[j] >> 3));
  return n;
}
static iptr jolt_a_write_s16(ptr v, iptr start, uptr p, iptr n) {
  const jolt_a_cell *restrict s = JOLT_A_CELLS(v, start);
  jolt_a_s16 *restrict d = (jolt_a_s16 *)p;
  JOLT_A_LOOP(n, d[j] = (int16_t)(uint16_t)((uint64_t)s[j] >> 3));
  return n;
}
static iptr jolt_a_write_f32(ptr v, iptr start, uptr p, iptr n) {
  const double *restrict s = JOLT_A_DOUBLES(v, start);
  jolt_a_f32 *restrict d = (jolt_a_f32 *)p;
  JOLT_A_LOOP(n, d[j] = (float)s[j]);
  return n;
}
static iptr jolt_a_write_f64(ptr v, iptr start, uptr p, iptr n) {
  memcpy((void *)p, JOLT_A_DOUBLES(v, start), (size_t)n * 8);
  return n;
}

static void jolt_register_arrays(void) {
  Sforeign_symbol("jolt_a_read_s64", (void *)jolt_a_read_s64);
  Sforeign_symbol("jolt_a_read_s32", (void *)jolt_a_read_s32);
  Sforeign_symbol("jolt_a_read_s16", (void *)jolt_a_read_s16);
  Sforeign_symbol("jolt_a_read_f32", (void *)jolt_a_read_f32);
  Sforeign_symbol("jolt_a_read_f64", (void *)jolt_a_read_f64);
  Sforeign_symbol("jolt_a_write_s64", (void *)jolt_a_write_s64);
  Sforeign_symbol("jolt_a_write_s32", (void *)jolt_a_write_s32);
  Sforeign_symbol("jolt_a_write_s16", (void *)jolt_a_write_s16);
  Sforeign_symbol("jolt_a_write_f32", (void *)jolt_a_write_f32);
  Sforeign_symbol("jolt_a_write_f64", (void *)jolt_a_write_f64);
}
#else
static void jolt_register_arrays(void) {}
#endif

static void jolt_register_natives(void) {
  jolt_register_zlib();
  jolt_register_arrays();
}

#endif
