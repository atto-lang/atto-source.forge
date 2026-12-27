#ifndef ATTO_CHECKED_WIDE_H
#define ATTO_CHECKED_WIDE_H

#include <stdint.h>

// Internal fixed-width lowering helper, little-significance-first limbs.
// Input and output buffers must each hold n words. Exact aliasing is safe.
// No destination writes occur on failure. These statuses are internal.
enum atto_wide_status { ATTO_WIDE_OK, ATTO_WIDE_OVERFLOW, ATTO_WIDE_ZERO_DIVISOR, ATTO_WIDE_INVALID };
enum atto_wide_op { ATTO_WIDE_ADD, ATTO_WIDE_SUB, ATTO_WIDE_MUL, ATTO_WIDE_DIV, ATTO_WIDE_REM };

static inline uint32_t atto_wide_shift(uint32_t *x, unsigned n, uint32_t bit) {
    for (unsigned i = 0; i < n; ++i) {
        uint32_t next = x[i] >> 31;
        x[i] = (x[i] << 1) | bit;
        bit = next;
    }
    return bit;
}

// Subtraction adds the one's complement and one. Return carry or borrow.
static inline uint32_t atto_wide_sum(uint32_t *out, const uint32_t *x,
                                    const uint32_t *y, unsigned n, unsigned sub) {
    uint32_t carry = sub;
    for (unsigned i = 0; i < n; ++i) {
        uint32_t partial = x[i] + (sub ? ~y[i] : y[i]);
        uint32_t value = partial + carry;
        carry = (partial < x[i]) | (value < partial);
        out[i] = value;
    }
    return carry ^ sub;
}

static inline void atto_wide_neg(uint32_t *x, unsigned n) {
    uint32_t carry = 1;
    for (unsigned i = 0; i < n; ++i) {
        x[i] = ~x[i] + carry;
        carry &= (x[i] == 0);
    }
}

static inline int atto_wide_ge(const uint32_t *x, const uint32_t *y, unsigned n) {
    while (n) {
        --n;
        if (x[n] != y[n]) return x[n] > y[n];
    }
    return 1;
}

static inline enum atto_wide_status atto_wide_checked(
    uint32_t *out, const uint32_t *left, const uint32_t *right,
    unsigned n, unsigned is_signed, unsigned op) {
    if (!out || !left || !right || (n != 4 && n != 8) || is_signed > 1 || op > ATTO_WIDE_REM)
        return ATTO_WIDE_INVALID;
    uint32_t x[8], y[8], r[8], rem[8];
    for (unsigned i = 0; i < n; ++i) {
        x[i] = left[i];
        y[i] = right[i];
        r[i] = rem[i] = 0;
    }
    unsigned sx = is_signed & (x[n-1] >> 31), sy = is_signed & (y[n-1] >> 31);
    if (op <= ATTO_WIDE_SUB) {
        unsigned sub = op == ATTO_WIDE_SUB;
        unsigned lost = atto_wide_sum(r, x, y, n, sub);
        if (is_signed ? ((sx ^ sy) == sub && (r[n-1] >> 31) != sx) : lost)
            return ATTO_WIDE_OVERFLOW;
    } else {
        if (sx) atto_wide_neg(x, n);
        if (sy) atto_wide_neg(y, n);
        unsigned bits = 32u * n;
        if (op == ATTO_WIDE_MUL) {
            // Horner evaluation. Each prefix is nonnegative and cannot
            // decrease, so an overflowing prefix implies an overflowing product.
            while (bits--) {
                if (atto_wide_shift(r, n, 0)) return ATTO_WIDE_OVERFLOW;
                if (((y[bits/32] >> (bits%32)) & 1) && atto_wide_sum(r, r, x, n, 0))
                    return ATTO_WIDE_OVERFLOW;
            }
        } else {
            uint32_t any = 0;
            for (unsigned i = 0; i < n; ++i) any |= y[i];
            if (!any) return ATTO_WIDE_ZERO_DIVISOR;
            // The remainder never exceeds the dividend prefix consumed so far.
            while (bits--) {
                atto_wide_shift(rem, n, (x[bits/32] >> (bits%32)) & 1);
                if (atto_wide_ge(rem, y, n)) {
                    atto_wide_sum(rem, rem, y, n, 1);
                    r[bits/32] |= (uint32_t)1 << (bits%32);
                }
            }
            if (op == ATTO_WIDE_REM) {
                for (unsigned i = 0; i < n; ++i) r[i] = rem[i];
                sy = 0;
            }
        }
        if (is_signed && (r[n-1] >> 31)) {
            if (sx == sy || r[n-1] != ((uint32_t)1 << 31)) return ATTO_WIDE_OVERFLOW;
            for (unsigned i = 0; i + 1 < n; ++i)
                if (r[i]) return ATTO_WIDE_OVERFLOW;
        }
        if (sx != sy) atto_wide_neg(r, n);
    }
    for (unsigned i = 0; i < n; ++i) out[i] = r[i];
    return ATTO_WIDE_OK;
}
#endif
