#!/usr/bin/env python3
"""Finite abstract reactor audit: two timer slots, bounded ready count, one
poll lease, independent worker dequeue, delayed sticky wake and discrete time.
No production refinement, fairness, wall-clock latency or unbounded proof.
"""
from collections import deque
from dataclasses import dataclass, replace

CAP = 2
NONE = 3  # infinity; modeled finite deadlines are 0..2
FREE, ENTER, WAIT, RETURN = range(4)
MUTANTS = ('no_submit_wake', 'no_earlier_timer_wake', 'no_close_wake',
           'nonsticky_wake', 'ignore_deadline')

@dataclass(frozen=True, slots=True)
class State:
    q: int = 0
    timers: tuple = (NONE, NONE)
    now: int = 0
    phase: int = FREE
    deadline: int = NONE
    may_wait: bool = False
    sticky: bool = False
    owed: bool = False
    closed: bool = False


def promote(s):
    timers = list(s.timers)
    q = s.q
    for i in sorted(range(len(timers)), key=lambda i: timers[i]):
        if q < CAP and timers[i] <= s.now:
            timers[i] = NONE
            q += 1
    return replace(s, q=q, timers=tuple(timers))


def transitions(s, mutant):
    leased = s.phase != FREE
    if not s.closed and s.q < CAP:
        yield 'publish', replace(s, q=s.q+1,
            owed=s.owed or (leased and mutant != 'no_submit_wake'))
    if not s.closed:
        for i, old in enumerate(s.timers):
            if old == NONE:
                for d in range(s.now, NONE):
                    ts = list(s.timers); ts[i] = d
                    wake = leased and min(ts) < min(s.timers)
                    yield f'arm({i},{d})', replace(s, timers=tuple(ts),
                        owed=s.owed or (wake and mutant != 'no_earlier_timer_wake'))
            else:
                ts = list(s.timers); ts[i] = NONE
                yield f'cancel({i})', replace(s, timers=tuple(ts),
                    owed=s.owed or (leased and min(ts) != min(s.timers)))
        yield 'seal', replace(s, closed=True, timers=(NONE, NONE),
            owed=s.owed or mutant != 'no_close_wake')
    if s.owed:
        sticky = s.sticky or mutant != 'nonsticky_wake' or s.phase == WAIT
        yield 'deliver wake', replace(s, owed=False, sticky=sticky)
    if s.now < NONE-1:
        yield 'tick', replace(s, now=s.now+1)
    # An independent worker can claim work even while another owns the poll lease.
    if s.q:
        t = replace(s, q=s.q-1)
        yield 'worker dequeue', t if s.closed else promote(t)
    if s.phase == FREE and not s.closed:
        t = promote(s)
        if t != s:
            yield 'promote', t
        else:
            yield 'lease', replace(s, phase=ENTER, may_wait=(s.q==0),
                deadline=NONE if mutant == 'ignore_deadline' else min(s.timers))
    if s.phase == ENTER:
        immediate = not s.may_wait or s.sticky or s.deadline <= s.now
        yield 'enter poll', replace(s, phase=RETURN if immediate else WAIT,
            sticky=False if immediate else s.sticky)
    if s.phase == WAIT and (s.sticky or s.deadline <= s.now):
        yield 'poll returns', replace(s, phase=RETURN, sticky=False)
    if s.phase == RETURN:
        yield 'release lease', replace(s, phase=FREE, deadline=NONE, may_wait=False)


def violation(s):
    if not 0 <= s.q <= CAP:
        return 'queue capacity'
    if s.closed and min(s.timers) != NONE:
        return 'pending timer after seal'
    if (s.phase == WAIT and (s.q or s.closed or min(s.timers) <= s.now)
            and not s.sticky and not s.owed and s.deadline > s.now):
        return 'stranded runnable work, shutdown, or due timer'
    return None


def explore(mutant='none'):
    start = State()
    parents = {start: None}
    todo = deque([start]); edges = 0
    while todo:
        s = todo.popleft()
        error = violation(s)
        if error:
            trace = []; cur = s
            while parents[cur] is not None:
                prev, action = parents[cur]
                trace.append(action); cur = prev
            return len(parents), edges, error, list(reversed(trace))
        for action, t in transitions(s, mutant):
            edges += 1
            if t not in parents:
                parents[t] = (s, action); todo.append(t)
    return len(parents), edges, None, []


def main():
    n, e, error, trace = explore()
    if error or n < 2412 or e < 10956:
        raise RuntimeError(('baseline invalid or coverage shrank', n, e, error, trace))
    print(f'BASELINE PASS states={n} transitions={e}')
    for mutant in MUTANTS:
        _, _, error, trace = explore(mutant)
        if not error or not trace:
            raise RuntimeError(f'undetected mutant: {mutant}')
        print(f'MUTANT DETECTED {mutant}: {error}; trace: '+ ' -> '.join(trace))
    print(f'FORGE_REACTOR_WAKE_MODEL_PASS mutants={len(MUTANTS)}')


if __name__ == '__main__':
    main()
