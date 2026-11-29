#!/usr/bin/env python3
"""Generate checked byte-span arithmetic obligations and endian round trips.

The span is assumed live and exclusive; this does not prove pointer provenance,
actor ownership, compiler lowering, or concurrent access safety.
"""
print('(set-logic QF_BV)')
for bits in (32, 64):
    print(f'(declare-const length{bits} (_ BitVec {bits}))')
    print(f'(declare-const offset{bits} (_ BitVec 64))')
    length = f'length{bits}'
    offset = f'offset{bits}'
    wide = f'((_ zero_extend {65-bits}) {length})'
    len64 = f'((_ zero_extend 32) {length})' if bits == 32 else length
    for width in (1, 2, 4):
        w = f'(_ bv{width} {bits})'
        remaining = f'(bvsub {length} {w})'
        rem64 = f'((_ zero_extend 32) {remaining})' if bits == 32 else remaining
        guard = f'(and (bvsge {offset} (_ bv0 64)) (bvuge {length} {w}) (bvule {offset} {rem64}))'
        end = f'(bvadd ((_ zero_extend 1) {offset}) (_ bv{width} 65))'
        oracle = f'(and (bvsge {offset} (_ bv0 64)) (bvule {end} {wide}))'
        print(f'(echo "bounds-equivalence-{bits}-{width}")\n(push)\n(assert (distinct {guard} {oracle}))\n(check-sat)\n(pop)')
        last = f'(bvadd {offset} (_ bv{width-1} 64))'
        print(f'(echo "last-byte-in-span-{bits}-{width}")\n(push)\n(assert {guard})\n(assert (or (bvult {last} {offset}) (bvuge {last} {len64})))\n(check-sat)\n(pop)')
        print(f'(echo "exact-fit-{bits}-{width}")\n(push)\n(assert (= {length} {w}))\n(assert (= {offset} (_ bv0 64)))\n(assert {guard})\n(check-sat)\n(pop)')
for width in (1, 2, 4):
    bits = width * 8
    value = f'value{bits}'
    print(f'(declare-const {value} (_ BitVec {bits}))')
    for endian in ('little', 'big'):
        shifts = [8 * (i if endian == 'little' else width-i-1) for i in range(width)]
        terms = [f'(bvshl ((_ zero_extend {bits-8}) ((_ extract {s+7} {s}) {value})) (_ bv{s} {bits}))' if bits > 8 else value for s in shifts]
        restored = terms[0]
        for term in terms[1:]:
            restored = f'(bvor {restored} {term})'
        print(f'(echo "round-trip-{endian}-{width}")\n(push)\n(assert (distinct {value} {restored}))\n(check-sat)\n(pop)')
