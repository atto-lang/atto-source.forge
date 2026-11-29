#!/usr/bin/env python3
"""Inductive frame-count abstraction for validated closed-recursive stages.

Premises: at most D expression frames plus one root per activation, at most
1024 recursive edges, and ordinary child pushes respect expression depth.
This is not an emitted-CFG refinement proof or an actor-heap lifetime proof.
"""
print('(set-logic QF_LIA)')
print('(declare-const a Int)\n(declare-const p Int)\n(declare-const c Int)\n(declare-const q Int)\n(declare-const k Int)')
for d in range(1, 65):
    limit = d + 1
    cap = 1025 * limit
    print(f'''(push)
(assert (and (<= 1 a) (<= a 1025) (<= 0 p) (<= p (* (- a 1) {limit})) (<= 1 c) (<= c {limit})))
(echo "bound-{d}")
(push)(assert (or (< (+ p c) 1) (> (+ p c) {cap})))(check-sat)(pop)
(echo "child-push-{d}")
(push)(assert (< c {limit}))(assert (or (> (+ c 1) {limit}) (> (+ p c 1) (* a {limit})) (> (+ p c 1) {cap})))(check-sat)(pop)
(echo "self-push-{d}")
(push)(assert (< a 1025))(assert (or (> (+ p c) (* a {limit})) (> (+ p c 1) (* (+ a 1) {limit})) (> (+ p c 1) {cap})))(check-sat)(pop)
(echo "child-pop-{d}")
(push)(assert (> c 1))(assert (or (< (- c 1) 1) (> (- c 1) {limit}) (> (+ p c (- 1)) (* a {limit}))))(check-sat)(pop)
(echo "root-pop-{d}")
(push)(assert (> a 1))(assert (= c 1))(assert (and (= p (+ q k)) (<= 0 q) (<= q (* (- a 2) {limit})) (<= 1 k) (<= k {limit})))(assert (or (< (+ q k) 1) (> (+ q k) (* (- a 1) {limit})) (distinct (+ q k) (- (+ p c) 1))))(check-sat)(pop)
(echo "capacity-witness-{d}")
(push)(assert (= a 1025))(assert (= p (* 1024 {limit})))(assert (= c {limit}))(assert (= (+ p c) {cap}))(check-sat)(pop)
(pop)''')
