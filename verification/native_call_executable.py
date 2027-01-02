#!/usr/bin/env python3
"""Real native x86-64 call/return, lazy branching and recursion proof.

The stage-0 compiler itself is C++ and this is not self-hosting.
"""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import signal
import subprocess
import sys
import tempfile
import hashlib

# Each tuple is (arguments..., value, typed variant, escaping ordinary effect).
EFFECT_CASES = (
    # Checked division: dynamic operands, truncation toward zero, both faults.
    ("index-division-positive", "int", "fnc calculate(int a, int b): int { return Integer.div_trunc(a, b); }\npub fnc main(): int { return calculate(84, 2); }\n", ((42,0,0),)),
    ("index-division-negative", "int", "fnc calculate(int a, int b): int { return Integer.div_trunc(a, b); }\npub fnc main(): int { return calculate(0 - 7, 3); }\n", ((-2,0,0),)),
    ("index-division-negative-divisor", "int", "fnc calculate(int a, int b): int { return Integer.div_trunc(a, b); }\npub fnc main(): int { return calculate(7, 0 - 3); }\n", ((-2,0,0),)),
    ("index-division-zero", "int", "fnc calculate(int a, int b): int { return Integer.div_trunc(a, b); }\npub fnc main(): int { return calculate(42, 0); }\n", ((0,0,65538),)),
    ("index-division-overflow", "int", "fnc calculate(int a, int b): int { return Integer.div_trunc(a, b); }\npub fnc main(): int { return calculate(0 - 9223372036854775807 - 1, 0 - 1); }\n", ((0,0,65537),)),
    # Identical UTF-8 source fixtures from AttoIndex run 46556778833.
    ("gradual-add", "int", "fnc calculate(int a, int b): int { return a + b; }\npub fnc main(): int { return calculate(40, 2); }\n", ((42,0,0),)),
    ("gradual-subtract", "int", "fnc calculate(int a, int b): int { return a - b; }\npub fnc main(): int { return calculate(44, 2); }\n", ((42,0,0),)),
    ("gradual-multiply", "int", "fnc calculate(int a, int b): int { return a * b; }\npub fnc main(): int { return calculate(6, 7); }\n", ((42,0,0),)),
    ("gradual-intermediate", "int", "fnc calculate(int a, int b): int { return (a + b) - b; }\npub fnc main(): int { return calculate(9223372036854775807, 1); }\n", ((0,0,65537),)),
    # Recovered unique boundary intentions from #248/#249. Preserve the
    # current three-channel ABI instead of restoring obsolete tag registers.
    ("recovered-overflow-before-divzero", "int",
     "fnc main(a:int):int{return (9223372036854775807+a)+(Integer.div_trunc(1,a-1));}",
     ((1,0,0,65537),(0,9223372036854775806,0,0))),
    ("recovered-none-lazy-overflow", "int",
     "fnc main(a:int):int{return match<int> None over on Some(n):int -> 9223372036854775807+a, on None:int -> 42, end;}",
     ((1,42,0,0),(2,42,0,0))),
    ("recovered-none-lazy-division", "int",
     "fnc main(a:int):int{return match<int> None over on Some(n):int -> Integer.div_trunc(n,a), on None:int -> 42, end;}",
     ((0,42,0,0),(1,42,0,0))),
    ("recovered-option-three-args", "int",
     "fnc value(a:int,b:int,c:int):Option<int>{return Some(Integer.div_trunc(a,b)+c);} fnc main(a:int,b:int,c:int):int{return match<int> value(a,b,c) over on Some(n):int -> n, on None:int -> 7, end;}",
     ((84,2,0,42,0,0),(84,2,7,49,0,0),(84,0,7,0,0,65538),(9223372036854775807,1,1,0,0,65537))),
    ("recovered-trap-no-stale-effect", "int",
     "fnc main(a:int):int{return (match<int> trap! (Integer.div_trunc(84,a)) over on Ok(n):int -> n, on Err():int -> 41, end)+1;}",
     ((0,42,0,0),(2,43,0,0))),
    ("recovered-nested-trap", "int",
     "fnc main(a:int):int{return match<int> trap! (match<int> trap! (Integer.div_trunc(84,a)) over on Ok(n):int -> n, on Err():int -> 42, end) over on Ok(m):int -> m, on Err():int -> 7, end;}",
     ((0,42,0,0),(2,42,0,0))),
    ("recovered-result-full-payload", "int",
     "fnc checked(a:int):Result<int,Error>{return Ok(a);} fnc main(a:int):int{return match<int> checked(a) over on Ok(n):int -> n, on Err():int -> 7, end;}",
     ((-9223372036854775808,-9223372036854775808,0,0),(9223372036854775807,9223372036854775807,0,0),(0,0,0,0))),
    ("recovered-option-payload-overflow", "int",
     "fnc value(a:int):Option<int>{return Some(9223372036854775807+a);} fnc main(a:int):int{return match<int> value(a) over on Some(n):int -> n, on None:int -> 7, end;}",
     ((1,0,0,65537),(0,9223372036854775807,0,0))),
    ("recovered-trap-linebreak", "result",
     "fnc main(a:int,b:int):Result<int,Error>{return trap!\n(Integer.div_trunc(a,b));}",
     ((5,2,2,0,0),(42,0,0,65538,0),(-9223372036854775808,-1,0,65537,0))),

    # Same full-width multiplication operands as Rust direct-call suite #895.
    # Native named-call ABI only, not lambda syntax or closure parity.
    ("checked-mul-callable-boundaries", "int",
     "fnc mul(a:int,b:int):int{return a*b;} fnc main(a:int,b:int):int{return mul(a,b);}",
     (
         (0,-9223372036854775808,0,0,0),
         (-9223372036854775808,0,0,0,0),
         (-1,-9223372036854775808,0,0,65537),
         (-9223372036854775808,-1,0,0,65537),
         (-9223372036854775808,1,-9223372036854775808,0,0),
         (1,-9223372036854775808,-9223372036854775808,0,0),
         (9223372036854775807,-1,-9223372036854775807,0,0),
         (9223372036854775807,2,0,0,65537),
         (3037000499,3037000499,9223372030926249001,0,0),
         (3037000500,3037000500,0,0,65537),
         (-3037000500,3037000500,0,0,65537),
         (-3037000499,3037000499,-9223372030926249001,0,0),
         (4294967296,4294967296,0,0,65537),
         (-4294967296,4294967296,0,0,65537),
         (7,-6,-42,0,0),
         (-7,-6,42,0,0),
     )),
    ("allocation-early-return", "int", "pub fnc main(int used,int cap):int{if used<0 || cap<0 then return 0; fi if used>=cap then return 0; fi return cap-used;}",
     ((-1,9223372036854775807,0,0,0),(0,-1,0,0,0),(0,9223372036854775807,9223372036854775807,0,0),(3,8,5,0,0),(8,8,0,0,0))),
    ("early-return-lazy-fault", "int", "fnc main(int x):int{if x eq 0 then return 42; fi if x eq 1 then return 7; fi return Integer.div_trunc(1,x-2);}",
     ((0,42,0,0),(1,7,0,0),(2,0,0,65538),(3,1,0,0))),
    ("named-fault-order", "int", "fnc pair(a:int,b:int):int{return a*10+b;} fnc main(x:int,y:int):int{return pair(b:Integer.div_trunc(42,x),a=9223372036854775807+y);}",
     ((0,1,0,0,65538),(1,1,0,0,65537),(2,-9223372036854775807,21,0,0))),
    ("named-fault-order-colon", "int", "fnc pair(a:int,b:int):int{return a*10+b;} fnc main(x:int,y:int):int{return pair(b:Integer.div_trunc(42,x),a:9223372036854775807+y);}",
     ((0,1,0,0,65538),(1,1,0,0,65537),(2,-9223372036854775807,21,0,0))),
    ("named-fault-order-equals", "int", "fnc pair(a:int,b:int):int{return a*10+b;} fnc main(x:int,y:int):int{return pair(b=Integer.div_trunc(42,x),a=9223372036854775807+y);}",
     ((0,1,0,0,65538),(1,1,0,0,65537),(2,-9223372036854775807,21,0,0))),
    ("named-fault-order-reverse-mixed", "int", "fnc pair(a:int,b:int):int{return a*10+b;} fnc main(x:int,y:int):int{return pair(b=Integer.div_trunc(42,x),a:9223372036854775807+y);}",
     ((0,1,0,0,65538),(1,1,0,0,65537),(2,-9223372036854775807,21,0,0))),
    ("private-eight-effect", "int", "fnc sum(a:int,b:int,c:int,d:int,e:int,f:int,g:int,h:int):int{return a+b+c+d+e+f+g+h;} fnc main(x:int):int{return sum(1,2,3,4,5,6,7,Integer.div_trunc(42,x));}",
     ((2,49,0,0),(0,0,0,65538))),
    ("private-eight-result", "result", "fnc sum(a:int,b:int,c:int,d:int,e:int,f:int,g:int,h:int):int{return a+b+c+d+e+f+g+h;} fnc main(x:int):Result<int,Error>{return trap! sum(1,2,3,4,5,6,7,x);}",
     ((14,42,0,0),(9223372036854775807,0,65537,0))),
    ("bool-option", "option", "fnc fits(int x):bool{return x>=-128 && x<=127;} fnc main(int x):Option<int>{return if fits(x) then Some(x) else None fi;}",
     ((-129,0,0,0),(-128,-128,1,0),(0,0,1,0),(127,127,1,0),(128,0,0,0))),
    ("bool-effect-trap", "result", "fnc test(int x):bool{return Integer.div_trunc(42,x) eq 21;} fnc main(int x):Result<int,Error>{return trap! (test(x) ? 42 : 7);}",
     ((2,42,0,0),(3,7,0,0),(0,0,65538,0))),
    ("bool-effect-option", "option", "fnc test(int x):bool{return Integer.div_trunc(42,x) eq 21;} fnc main(int x):Option<int>{return if test(x) then Some(x) else None fi;}",
     ((2,2,1,0),(3,0,0,0),(0,0,0,65538))),
    ("bool-guard", "int", "fnc good(int x):bool{return x>0;} fnc main(int x):int{guard good(x) {guard x eq 0 {return 9;} return 7;} return 42;}",
     ((-1,9,0,0),(0,7,0,0),(1,42,0,0))),
    ("option-payload-effect", "option", "fnc main(a:int):Option<int>{return Some(a+1);}",
     ((0,1,1,0),(9223372036854775807,0,0,65537))),
    ("option-predicate-effect", "option", "fnc main(a:int):Option<int>{return if a+1 eq 0 then None else Some(a) fi;}",
     ((-1,0,0,0),(0,0,1,0),(9223372036854775807,0,0,65537))),
    ("option-helper-effect", "option", "fnc f(a:int,b:int):Option<int>{return Some(Integer.div_trunc(a,b));} fnc main(a:int,b:int):Option<int>{return f(a,b);}",
     ((42,2,21,1,0),(42,0,0,0,65538))),
    ("ok-payload-effect", "result", "fnc main(a:int):Result<int,Error>{return Ok(a+1);}",
     ((0,1,0,0),(9223372036854775807,0,0,65537))),
    ("result-forward-effect", "result", "fnc f(a:int,b:int):Result<int,Error>{return Ok(Integer.div_trunc(a,b));} fnc main(a:int,b:int):Result<int,Error>{return f(a,b);}",
     ((42,2,21,0,0),(42,0,0,0,65538))),
    ("trap-catches-forward-effect", "result", "fnc f(a:int,b:int):Result<int,Error>{return Ok(Integer.div_trunc(a,b));} fnc main(a:int,b:int):Result<int,Error>{return trap! f(a,b);}",
     ((42,2,21,0,0),(42,0,0,65538,0))),
    ("trap-preserves-existing-err", "result", "fnc f(a:int,b:int):Result<int,Error>{return trap! (Integer.div_trunc(a,b));} fnc main(a:int,b:int):Result<int,Error>{return trap! f(a,b);}",
     ((42,2,21,0,0),(42,0,0,65538,0))),
    ("question-does-not-catch-effect", "result", "fnc f(a:int,b:int):Result<int,Error>{return Ok(Integer.div_trunc(a,b));} fnc main(a:int,b:int):Result<int,Error>{val q=f(a,b)?; return Ok(q);}",
     ((42,2,21,0,0),(42,0,0,0,65538))),
    ("question-propagates-err", "result", "fnc f(a:int,b:int):Result<int,Error>{return trap! (Integer.div_trunc(a,b));} fnc main(a:int,b:int):Result<int,Error>{val q=f(a,b)?; return Ok(q);}",
     ((42,2,21,0,0),(42,0,0,65538,0))),
    ("argument-effect", "result", "fnc f(a:int):Result<int,Error>{return Ok(a);} fnc main(a:int):Result<int,Error>{val q=f(a+1)?; return Ok(q);}",
     ((0,1,0,0),(9223372036854775807,0,0,65537))),
    ("trap-argument-effect", "result", "fnc f(a:int):Result<int,Error>{return Ok(a);} fnc main(a:int):Result<int,Error>{return trap! f(a+1);}",
     ((0,1,0,0),(9223372036854775807,0,65537,0))),
    ("effect-four-arguments", "int", "fnc main(a:int,b:int,c:int,d:int):int{return a+Integer.div_trunc(b*c,d);}",
     ((1,6,7,2,22,0,0),(1,6,7,0,0,0,65538))),
)
OPTION_CASES = (
    ("option-some", "fnc main(a:int):Option<int>{return Some(a);}",
     ((0,0,1),(-9223372036854775808,-9223372036854775808,1),(9223372036854775807,9223372036854775807,1))),
    ("option-none", "fnc main():Option<int>{return None;}", ((0,0),)),
    ("option-choice", "fnc main(a:int):Option<int>{return if a eq 0 then None else Some(a) fi;}",
     ((0,0,0),(-7,-7,1),(42,42,1))),
    ("option-forward", "fnc main(a:int):Option<int>{return find(a);} fnc find(a:int):Option<int>{return if a neq 5 then Some(a) else None fi;}",
     ((0,0,1),(5,0,0),(-5,-5,1))),
    ("option-multiframe", "fnc find(a:int):Option<int>{return Some(a);} fnc wrap(a:int):Option<int>{return find(a);} fnc main(a:int):Option<int>{return if a<0 then None else wrap(a) fi;}",
     ((-1,0,0),(0,0,1),(42,42,1))),
)
OPTION_INVALID = (
    ("bool-local-int-init", "fnc main():int{val bool b=1; return 42;}", "condition_not_bool"),
    ("bool-local-int-return", "fnc main():int{val bool b=true; return b;}", "Boolean is not an int"),
    ("bool-local-int-arithmetic", "fnc main():int{val bool b=true; return b+1;}", "Boolean is not an int"),
    ("bool-local-mutable", "fnc main():int{let bool b=true; return 42;}", "typed Boolean local requires immutable"),
    ("bool-local-set", "fnc main():int{val bool b=true; set b <- false; return 42;}", "scalar update requires a mutable int local"),
    ("bool-local-postfix", "fnc main():int{val bool b=true; if b¬ then return 42; fi return 0;}", "unexpected token"),
    ("bool-local-composite", "fnc main():int{val bool b=true; if b ¬eq true then return 42; fi return 0;}", "unexpected token"),
    ("bool-local-composite-equal", "fnc main():int{val bool b=true; if b ¬= true then return 42; fi return 0;}", "unexpected token"),
    ("option-int", "fnc main():Option<int>{return 42;}", "Option return requires"),
    ("option-bool", "fnc main():Option<int>{return Some(true);}", "Boolean is not an int"),
    ("option-int-condition", "fnc main():Option<int>{return if 1 then None else Some(0) fi;}", "condition_not_bool"),
    ("option-to-int", "fnc find():Option<int>{return None;} fnc main():int{return find();}", "scalar Option call type mismatch"),
    ("option-from-int", "fnc find():int{return 0;} fnc main():Option<int>{return find();}", "scalar Option call type mismatch"),
    ("option-trap-nesting", "fnc find():Option<int>{return None;} fnc main():Result<int,Error>{return trap! find();}", "scalar Option call type mismatch"),
    ("option-none-call", "fnc main():Option<int>{return None();}", "unexpected token"),
    ("option-nested", "fnc main():Option<Option<int>>{return None;}", "unexpected token"),
)
RESULT_CASES = (
    ("result-ok", "fnc main(a:int):Result<int,Error>{return Ok(a);}", ((0,0,0),(-7,-7,0),(42,42,0))),
    ("result-ok-propagate", "fnc divide(a:int,b:int):Result<int,Error>{return trap! (Integer.div_trunc(a,b));} fnc main(a:int,b:int):Result<int,Error>{val q=divide(a,b)?; return Ok(q);}",
     ((84,2,42,0),(1,0,0,65538),(-9223372036854775808,-1,0,65537))),
    ("result-ok-flat", "fnc f(a:int):Result<int,Error>{return Ok(a);} fnc main(a:int):Result<int,Error>{return trap! f(a);}", ((0,0,0),(42,42,0))),

    ("result-helper-propagate", "fnc divide(int a,int b):Result<int,Error>{return trap! (Integer.div_trunc(a,b));} fnc main(int a,int b):Result<int,Error>{val q=divide(a,b)?; return trap! (q*2);}",
     ((84,2,84,0),(-5,2,-4,0),(42,0,0,65538),(-9223372036854775808,-1,0,65537),(9223372036854775807,1,0,65537))),
    ("result-forward-call", "fnc main(a:int,b:int):Result<int,Error>{return divide(a,b);} fnc divide(a:int,b:int):Result<int,Error>{return trap (Integer.div_trunc(a,b));}",
     ((5,2,2,0),(1,0,0,65538),(-9223372036854775808,-1,0,65537))),
    ("result-flat-helper", "fnc divide(a:int,b:int):Result<int,Error>{return trap! (Integer.div_trunc(a,b));} fnc main(a:int,b:int):Result<int,Error>{return trap! divide(a,b);}",
     ((5,2,2,0),(1,0,0,65538),(-9223372036854775808,-1,0,65537))),
    ("result-local-multiple-use", "fnc divide(a:int,b:int):Result<int,Error>{return trap! (Integer.div_trunc(a,b));} fnc main(a:int,b:int):Result<int,Error>{val q=divide(a,b)?; return trap! (q+q);}",
     ((6,3,4,0),(1,0,0,65538),(9223372036854775807,1,0,65537))),
    ("result-skip-continuation", "fnc divide(a:int,b:int):Result<int,Error>{return trap! (Integer.div_trunc(a,b));} fnc main(a:int,b:int):Result<int,Error>{val q=divide(a,b)?; return trap! (9223372036854775807+1);}",
     ((1,0,0,65538),(1,1,0,65537))),
    ("result-multiple-frames", "fnc divide(a:int,b:int):Result<int,Error>{return trap! (Integer.div_trunc(a,b));} fnc twice(a:int,b:int):Result<int,Error>{val q=divide(a,b)?; return trap! (q*2);} fnc main(a:int,b:int):Result<int,Error>{val q=twice(a,b)?; return trap! (q+1);}",
     ((6,3,5,0),(1,0,0,65538),(-9223372036854775808,-1,0,65537))),

    ("trap-bang", "fnc main(a:int,b:int):Result<int,Error>{return trap! (Integer.div_trunc(a,b));}",
     ((5,2,2,0),(-5,2,-2,0),(42,0,0,65538),(-9223372036854775808,-1,0,65537))),
    ("trap-bare", "fnc main(a:int,b:int):Result<int,Error>{^ trap (Integer.div_trunc(a,b));}",
     ((5,2,2,0),(0,1,0,0),(42,0,0,65538),(-9223372036854775808,-1,0,65537))),
    ("trap-bang-tab", "fnc main(a:int,b:int):Result<int,Error>{return trap!\t(Integer.div_trunc(a,b));}",
     ((7,2,3,0),(-7,3,-2,0),(42,0,0,65538),(-9223372036854775808,-1,0,65537))),
    ("trap-flat", "fnc main(a:int,b:int):Result<int,Error>{return trap! trap (Integer.div_trunc(a,b));}",
     ((5,2,2,0),(42,0,0,65538),(-9223372036854775808,-1,0,65537))),
    ("trap-call", "fnc q(a:int,b:int):int{return Integer.div_trunc(a,b);} fnc wrap(a:int,b:int):int{return q(a,b)+1;} fnc main(a:int,b:int):Result<int,Error>{return trap! wrap(a,b);}",
     ((84,2,43,0),(42,0,0,65538),(-9223372036854775808,-1,0,65537),(9223372036854775807,1,0,65537))),
    ("trap-lazy", "fnc main(a:int):Result<int,Error>{return trap! (a eq 0 ? 42 : Integer.div_trunc(84,a));}",
     ((0,42,0),(2,42,0),(-2,-42,0))),
    ("trap-order", "fnc main(a:int):Result<int,Error>{return trap! ((Integer.div_trunc(1,a))+(9223372036854775807+1));}",
     ((0,0,65538),(1,0,65537))),
)
# Each row is (arguments..., value, status). All rows of a case run in order in
# one process, so an error that outlives its own call changes a later row.
SEQUENCE_CASES = (
    ("division-recovery", "int", "fnc main(a:int,b:int):int{return Integer.div_trunc(a,b);}",
     ((42,0,0,65538),(84,2,42,0),(-9223372036854775808,-1,0,65537),(-7,3,-2,0),(42,0,0,65538),
      (-9223372036854775808,-1,0,65537),(84,2,42,0))),
    ("trap-division-recovery", "result", "fnc q(a:int,b:int):int{return Integer.div_trunc(a,b);} fnc main(a:int,b:int):Result<int,Error>{return trap! q(a,b);}",
     ((42,0,0,65538),(84,2,42,0),(-9223372036854775808,-1,0,65537),(-7,3,-2,0),(42,0,0,65538),
      (-9223372036854775808,-1,0,65537),(84,2,42,0))),
)
RESULT_INVALID = (
    ("bang-adjacent-paren", "fnc main():Result<int,Error>{return trap!(Integer.div_trunc(7,2));}", "E_BANG_KEYWORD_WHITESPACE"),
    ("bang-adjacent-number", "fnc main():Result<int,Error>{return trap!42;}", "E_BANG_KEYWORD_WHITESPACE"),
    ("bang-adjacent-keyword", "fnc main():Result<int,Error>{return trap!trap 42;}", "E_BANG_KEYWORD_WHITESPACE"),
    ("bang-adjacent-comment", "fnc main():Result<int,Error>{return trap!//comment\n42;}", "E_BANG_KEYWORD_WHITESPACE"),
    ("bang-adjacent-block-comment", "fnc main():Result<int,Error>{return trap!/*gap*/ (Integer.div_trunc(84,2));}", "E_BANG_KEYWORD_WHITESPACE"),
    ("trap-double-bang", "fnc main():Result<int,Error>{return trap!! (Integer.div_trunc(84,2));}", "E_BANG_KEYWORD_WHITESPACE"),
    ("copy-double-bang-adjacent", "fnc main():int{return copy!!42;}", "E_BANG_KEYWORD_WHITESPACE"),
    ("ok-bool", "fnc main():Result<int,Error>{return Ok(false);}", "Boolean is not an int"),
    ("err-numeric", "fnc main():Result<int,Error>{return Err(65538);}", "Err requires typed Error payload lowering"),

    ("trap-bool", "fnc main():Result<int,Error>{return trap! true;}", "Boolean is not an int"),
    ("trap-int-return", "fnc main():int{return trap! 42;}", "reserved predicate word"),
    ("result-unwrapped", "fnc main():Result<int,Error>{return 42;}", "requires explicit trap"),
    ("result-to-int", "fnc f():Result<int,Error>{return trap! 42;} fnc main():int{return f();}", "scalar Result call type mismatch"),
    ("result-bind-int", "fnc f():int{return 42;} fnc main():Result<int,Error>{val q=f()?; return trap! q;}", "scalar Result call type mismatch"),
    ("result-bind-noncall", "fnc main():Result<int,Error>{val q=42?; return trap! q;}", "postfix ? requires a Result callable"),
    ("result-unbound-local", "fnc f(a:int):Result<int,Error>{return trap! a;} fnc main():Result<int,Error>{val q=f(q)?; return trap! q;}", "unknown parameter"),
    ("result-shadow-param", "fnc f():Result<int,Error>{return trap! 1;} fnc main(q:int):Result<int,Error>{val q=f()?; return trap! q;}", "Result binding shadows a parameter"),
    ("result-recursive", "fnc main():Result<int,Error>{return trap! main();}", "calls to scalar Result entry are unsupported"),
    ("trap-unary-precedence", "fnc main():Result<int,Error>{return trap! 5*2;}", "unexpected token"),
)
POSITIVE = (
    ("bool-local-unicode", "fnc main(int x):int{val bool β=x eq 0; if ¬β then return 42; fi return 7;}", ((0,7),(1,42),(-1,42))),
    ("bool-local-chain", "fnc main(int x):int{val bool a=x eq 0; const bool b=¬a; if b && ¬a then return 42; fi return 0;}", ((0,0),(1,42))),
    ("bool-local-eager", "fnc main():int{val bool b=false; if b && ¬b then return 7; fi return 42;}", ((42,),)),
    ("unicode-named-call", "fnc 合計(int α,int 𠮷):int{return α+𠮷;} fnc main():int{return 合計(𠮷:2,α:40);}", ((42,),)),
    ("unicode-local-case", "fnc main():int{val int α=40; val int Α=2; return α+Α;}", ((42,),)),
    ("unicode-not-dynamic", "fnc main(int x):int{if ¬(x eq 0) then return 42; fi return 7;}", ((0,7),(1,42),(-1,42))),
    ("unicode-not-precedence", "fnc main():int{if ¬false && true then return 42; fi return 0;}", ((42,),)),
    ("unicode-not-nested", "fnc main():int{if ¬¬true then return 42; fi return 0;}", ((42,),)),
    ("unicode-not-lazy", "fnc main():int{if false && ¬(Integer.div_trunc(1,0) eq 0) then return 7; fi return 42;}", ((42,),)),
    ("named-dual-colon", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(b:2,a:4);}", ((42,),)),
    ("named-dual-equals", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(b=2,a=4);}", ((42,),)),
    ("named-dual-reverse-mixed", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(b=2,a:4);}", ((42,),)),
    ("named-dual-comment-equals", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(b /* label gap */ =2,a:4);}", ((42,),)),
    ("named-dual-nested-equals", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(b:f(b=2,a:0),a:f(b:4,a=0));}", ((42,),)),
    ("named-reversed", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(b:2,a=4);}", ((42,),)),
    ("named-mixed", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(2,b=4);}", ((24,),)),
    ("named-eight", "fnc f(a:int,b:int,c:int,d:int,e:int,f:int,g:int,h:int):int{return a+2*b+3*c+4*d+5*e+6*f+7*g+8*h;} fnc main():int{return f(h:8,g=7,f:6,e=5,d:4,c=3,b:2,a=1);}", ((204,),)),
    ("named-nested", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(b:f(b:2,a=1),a:f(b=3,a:4));}", ((442,),)),
    ("integer-and-runtime", "fnc main(a:int,b:int):int{return a & b;}", ((15,42,10),(-1,42,42),(0,-1,0),(-9223372036854775808,-1,-9223372036854775808))),
    ("integer-and-precedence", "fnc main(a:int):int{return (a+1 & 7) ^^ 4;}", ((42,7),(2,7),(7,4))),
    ("integer-and-alignment", "fnc aligned(a:int):bool{if a <= 0 then return false; fi return (a & (a-1)) eq 0;} fnc main(a:int):int{return aligned(a) ? 42 : 7;}", ((8,42),(3,7),(0,7),(-1,7),(4611686018427387904,42))),
    ("private-five", "fnc weighted(a:int,b:int,c:int,d:int,e:int):int{return a+2*b+3*c+4*d+5*e;} fnc main():int{return weighted(1,2,3,4,5);}", ((55,),)),
    ("private-seven", "fnc weighted(a:int,b:int,c:int,d:int,e:int,f:int,g:int):int{return a+2*b+3*c+4*d+5*e+6*f+7*g;} fnc main():int{return weighted(1,2,3,4,5,6,7);}", ((140,),)),
    ("private-eight", "fnc weighted(a:int,b:int,c:int,d:int,e:int,f:int,g:int,h:int):int{return a+2*b+3*c+4*d+5*e+6*f+7*g+8*h;} fnc main(x:int):int{return weighted(1,2,3,4,5,6,7,x);}", ((8,204),(0,140),(-8,76))),
    ("private-nested", "fnc weighted(a:int,b:int,c:int,d:int,e:int):int{return a+2*b+3*c+4*d+5*e;} fnc main():int{return weighted(1,2,3,4,weighted(1,2,3,4,5));}", ((305,),)),
    ("shared-rs-quotient", (Path(__file__).resolve().parent.parent /
      "contracts/numeric-parity-v1/214-checked-literal-quotient.atto").read_text(encoding="utf8").removesuffix("\n"), ((42,),)),
    ("shared-rs-quotient-endpoints", (Path(__file__).resolve().parent.parent /
      "contracts/numeric-parity-v1/215-checked-literal-quotient-endpoints.atto").read_text(encoding="utf8").removesuffix("\n"), ((42,),)),
    ("signed-division", "fnc main(a:int,b:int):int{return Integer.div_trunc(a,b);}",
     ((5,2,2),(-5,2,-2),(5,-2,-2),(-5,-2,2),(9007199254740993,1,9007199254740993),
      (-9223372036854775808,1,-9223372036854775808),(9223372036854775807,3,3074457345618258602),
      (0,-1,0),(-9223372036854775808,2,-4611686018427387904),
      (9223372036854775807,-1,-9223372036854775807))),
    ("division-precedence", "fnc main(a:int):int{return 2+Integer.div_trunc(a,3)*4;}", ((8,10),(-8,-6))),
    ("division-lazy", "fnc main(a:int):int{return a eq 0 ? 42 : Integer.div_trunc(84,a);}", ((0,42),(2,42),(-2,-42))),
    ("division-third-argument", "fnc q(a:int,b:int,c:int):int{return Integer.div_trunc(a,b)+c;} fnc main(a:int,b:int,c:int):int{return q(a,b,c);}",
     ((84,2,7,49),(-5,2,42,40))),
    ("factorial", "fnc fact(n:int):int{return if n<=1 then 1 else n*fact(n-1) fi;}"
     " fnc main(n:int):int{return fact(n);}",
     ((0,1),(1,1),(5,120),(10,3628800),(20,2432902008176640000))),
    ("fibonacci", "fnc fib(n:int)->int{return if n<=1 then n else fib(n-1)+fib(n-2) fi;}"
     " fnc main(n:int):int{return fib(n);}",
     ((0,0),(1,1),(6,8),(12,144))),
    ("mutual", "fnc even(n:int):int{return if n==0 then 1 else odd(n-1) fi;}"
     " fnc odd(n:int):int{return if n==0 then 0 else even(n-1) fi;}"
     " fnc main(n:int):int{return even(n);}",
     ((0,1),(1,0),(6,1),(11,0))),
    ("nested", "fnc scale(x:int,y:int):int{return x*y;}"
     " fnc add(x:int,y:int):int{return x+y;}"
     " fnc main(a:int,b:int):int{return add(scale(a,2),scale(b,3));}",
     ((7,5,29),(-9,8,6),(0,0,0))),
    ("lazy", "fnc main(x:int):int{return if x>0 then 100+x else if x<0 then -100+x else 0 fi fi;}",
     ((-5,-105),(0,0),(5,105))),
    ("signed-comparisons", "fnc main(a:int,b:int):int{return if a<b then 1 else if a>=b then 2 else 3 fi fi;}",
     ((-9223372036854775808,9223372036854775807,1),(2,2,2),(10,2,2))),
    ("typed-equality", "fnc main(a:int,b:int):int{^ a eq b ? 42 : 7;}",
     ((0,0,42),(1,2,7),(-9223372036854775808,-9223372036854775808,42))),
    ("typed-neq", "fnc main(a:int,b:int):int{return if a neq b then 42 else 7 fi;}",
     ((1,2,42),(2,2,7))),
    ("typed-bang-eq", "fnc main(a:int,b:int):int{return a !eq b ? 42 : 7;}",
     ((1,2,42),(2,2,7))),
    ("ifnot", "fnc main(a:int):int{return ifnot a eq 0 then 42 else 7 fi;}",
     ((-1,42),(0,7),(1,42))),
    ("unless", "fnc main(a:int):int{return unless a eq 0 then 42 else 7 fi;}",
     ((-1,42),(0,7),(1,42))),
    ("lazy-ternary", "fnc main(a:int):int{return a eq 0 ? 42 : 9223372036854775807+a;}",
     ((0,42),(-1,9223372036854775806))),
    ("lazy-negated", "fnc main(a:int):int{return unless a eq 1 then 42 else 9223372036854775807+a fi;}",
     ((2,42),(0,42))),
    ("bool-equality", "fnc main(a:int):int{return (a eq 0) eq true ? 42 : 7;}",
     ((0,42),(1,7))),
    ("explicit-arm-result", "fnc main(a:int):int{return (a eq 0 ? { return 40; } : { ^ 5; })+2;}",
     ((0,42),(1,7),(-1,7))),
    ("explicit-arm-lazy", "fnc main(a:int):int{return a eq 1 ? { ^ 42; } : { return 9223372036854775807+a; };}",
     ((1,42),(0,9223372036854775807),(-1,9223372036854775806))),
    ("explicit-arm-nested", "fnc main(a:int):int{return a eq 0 ? {return a eq 1 ? 7 : 42;} : {^ 9;};}",
     ((0,42),(1,9))),
    ("nested-ternary", "fnc main(a:int):int{return a eq 0 ? 42 : a eq 1 ? 7 : 9;}",
     ((0,42),(1,7),(2,9))),
    ("logical-and-lazy", "fnc main(a:int):int{return a eq 0 && 9223372036854775807+a eq 0 ? 7 : 42;}",
     ((0,42),(1,42),(-1,42))),
    ("logical-or-lazy", "fnc main(a:int):int{return a eq 1 || 9223372036854775807+a eq 0 ? 42 : 7;}",
     ((1,42),(0,7),(-1,7))),
    ("logical-precedence", "fnc main(a:int):int{return a eq 0 || a eq 1 && false ? 42 : 7;}",
     ((0,42),(1,7),(2,7))),
    ("logical-nested", "fnc main(a:int):int{return ifnot (a eq 0 || a eq 1) && true then 42 else 7 fi;}",
     ((0,7),(1,7),(2,42))),
    ("guard-brace-continue", "// Same semantic behavior as keyword-continue.atto.\npub fnc main(): int {\n  guard true { return 0; }\n  return 42;\n}", ((42,),)),
    ("guard-brace-failure", "// False guard executes terminal failure block.\npub fnc main(): int {\n  guard false { return 0; }\n  return 42;\n}", ((0,),)),
    ("guard-keyword-continue", "// Same semantic behavior as brace-continue.atto.\npub fnc main(): int {\n  guard true else\n    return 0;\n  end\n  return 42;\n}", ((42,),)),
    ("guard-keyword-failure", "// False guard executes terminal failure block.\npub fnc main(): int {\n  guard false else\n    return 0;\n  end\n  return 42;\n}", ((0,),)),
    ("guard-canonical-scalar", (Path(__file__).resolve().parent.parent /
      "contracts/guard-v1/canonical-scalar.atto").read_text(encoding="utf8").removesuffix("\n"), ((42,),)),
    ("guard-nested-keyword", "fnc main(x:int):int{guard x>0 else guard x eq 0 {^ 9;} ^ 7; end ^ 42;}",
     ((-1,9),(0,7),(1,42))),
    ("guard-nested-brace", "fnc main(x:int):int{guard x>0 {guard x eq 0 else ^ 9; end return 7;} return 42;}",
     ((-1,9),(0,7),(1,42))),
    ("guard-nested-lazy", "fnc main(x:int):int{guard x eq 1 {guard 9223372036854775807+x eq 0 {return 9;} return 7;} return 42;}",
     ((1,42),(0,9))),
    ("guard-nested-error-path-order", "fnc main(x:int):int{guard x eq 1 {guard x neq 0, Integer.div_trunc(1,x) eq 0 {return 9;} return 7;} return 42;}", ((1,42),(0,9),(-1,9),(2,7))),
    ("guard-runtime", "fnc main(int a):int{guard a>0 {^ 1;} guard a<10, a neq 5 else return 2; end return 42;}",
     ((0,1),(3,42),(5,2),(11,2),(-1,1))),
    ("guard-lazy-checks", "fnc main(a:int):int{guard a eq 0, 9223372036854775807+a eq 0 {return 7;} return 42;}",
     ((0,7),(1,7),(-1,7))),
    ("guard-lazy-failure", "fnc main(a:int):int{guard a eq 1 {return 9223372036854775807+a;} return 42;}",
     ((1,42),(0,9223372036854775807))),
    ("guard-lazy-continuation", "fnc main(a:int):int{guard a eq 0 else return 42; end return 9223372036854775807+a;}",
     ((1,42),(0,9223372036854775807))),
    ("bool-xor-truth-table", "fnc main(a:int,b:int):int{return Xor(a eq 0,b eq 0) ? 42 : 7;}",
     ((0,0,7),(0,1,42),(1,0,42),(1,1,7))),
    ("bool-xor-composition", "fnc main(a:int):int{return Xor(a eq 0,true) && a neq 2 ? 42 : 7;}",
     ((0,7),(1,42),(2,7))),
    ("user-xor-call", "fnc Xor(a:int,b:int):int{return a+b;} fnc main():int{return Xor(19,23);}",
     ((42,),)),
    ("integer-xor-runtime", "fnc main(a:int,b:int):int{return a ^^ b;}",
     ((11,4,15),(-1,0,-1),(-1,-1,0),(-9223372036854775808,-1,9223372036854775807),(9223372036854775807,-9223372036854775808,-1))),
    ("integer-xor-precedence", "fnc main(a:int,b:int):int{return a+1 ^^ b*2;}",
     ((2,5,9),(0,1,3))),
    ("integer-xor-chain", "fnc main(a:int,b:int):int{return a ^^ b ^^ 7;}",
     ((11,4,8),(7,7,7))),
    ("integer-xor-caret", "fnc main(a:int,b:int):int{^ (a ^^ b) eq 15 ? 42 : 7;}",
     ((11,4,42),(1,2,7))),
    ("option-match-endpoints", "fnc main(a:int):int{return match<int> value(a) over on Some(n):int -> n, on None:int -> 7, end;} fnc value(a:int):Option<int>{return Some(a);}", ((0,0),(-9223372036854775808,-9223372036854775808),(9223372036854775807,9223372036854775807))),
    ("option-match-reversed", "fnc main():int{return match<int> None over on None:int -> 42, on Some(n):int -> 0, end;}", ((42,),)),
    ("option-match-lazy", "fnc main(a:int):int{return match<int> Some(a) over on Some(n):int -> n, on None:int -> Integer.div_trunc(1,0), end;}", ((42,42),(0,0))),
    ("option-match-nested", "fnc main(a:int):int{return match<int> Some(a) over on Some(n):int -> match<int> Some(2) over on Some(m):int -> n+m, on None:int -> 0, end, on None:int -> 0, end;}", ((40,42),(0,2))),
    ("option-match-tag-after-div", "fnc value(a:int):Option<int>{return Some(Integer.div_trunc(84,a));} fnc main(a:int):int{return match<int> value(a) over on Some(n):int -> n, on None:int -> 0, end;}", ((2,42),(-2,-42))),
    ("result-match-local-trap", "fnc main(a:int):int{return match<int> trap! (Integer.div_trunc(84,a)) over on Ok(n):int -> n, on Err():int -> 7, end;}", ((2,42),(0,7),(-2,-42))),
    ("result-match-flat-forward", "fnc main(a:int):int{return match<int> trap value(a) over on Err():int -> 7, on Ok(n):int -> n, end;} fnc value(a:int):Result<int,Error>{return trap! (Integer.div_trunc(84,a));}", ((2,42),(0,7))),
    ("result-match-direct-call", "fnc main(a:int):int{return match<int> value(a) over on Ok(n):int -> n, on Err():int -> 7, end;} fnc value(a:int):Result<int,Error>{return trap! (Integer.div_trunc(84,a));}", ((2,42),(0,7))),
    ("result-match-trap-ok", "fnc main(a:int):int{return match<int> trap! Ok(a) over on Ok(n):int -> n, on Err(_):int -> 7, end;}", ((42,42),(-9223372036854775808,-9223372036854775808))),
    ("result-match-trap-ok-fault", "fnc main(a:int):int{return match<int> trap! Ok(Integer.div_trunc(84,a)) over on Ok(n):int -> n, on Err(_):int -> 7, end;}", ((2,42),(0,7))),
    ("result-match-wildcards", "fnc main(a:int):int{return match<int> trap! (Integer.div_trunc(84,a)) over on Ok(_):int -> 42, on Err(_):int -> 7, end;}", ((2,42),(0,7))),
    ("result-match-lazy", "fnc main(a:int):int{return match<int> Ok(a) over on Ok(n):int -> n, on Err():int -> Integer.div_trunc(1,0), end;}", ((42,42),(0,0))),
    ("result-match-nested", "fnc main(a:int):int{return match<int> Ok(a) over on Ok(n):int -> match<int> trap! (Integer.div_trunc(2,0)) over on Ok(m):int -> m, on Err():int -> n+2, end, on Err():int -> 0, end;}", ((40,42),(0,2))),
    ("closed-match-default-false", "fnc main(a:int):int{return match a eq 0 over on true -> 7, on _ -> Integer.div_trunc(84,a) end;}", ((0,7),(2,42))),
    ("closed-match-default-true", "fnc main(a:int):int{return match a eq 0 over on false -> Integer.div_trunc(84,a), on _ -> { val int x = 7; return x; } end;}", ((0,7),(2,42))),
    ("closed-match-only-default", "fnc main(a:int):int{return match a eq 0 over on _ -> 42 end;}", ((0,42),(1,42))),
    ("closed-match-fixed-val-const", "fnc main(a:int):int{val int result = match a eq 0 over on true -> { val int local = 7; return local; } on false -> { const int local = 9; return local; } end; return result;}", ((0,7),(1,9),(-1,9))),
    ("closed-match-implicit-fixed", "fnc main():int{return match true over on true -> { int local = 40; return local+2; } on false -> { return 0; } end;}", ((42,),)),
    ("closed-match-fixed-const-lazy", "fnc main(a:int):int{return match a eq 0 over on true -> { const int local = 42; return local; } on false -> { const int local = Integer.div_trunc(84,a); return local; } end;}", ((0,42),(2,42),(-2,-42))),
    ("no-args", "fnc main():int{return 42;}", ((42,),)),
)
# Exact shared Git blobs, including the final newline added by build().
SHARED_FIXTURE_BLOBS = {
    "shared-rs-quotient": "e035aacc07e44b0c12e1f2ac08e03ca2bbbb00eb",
    "shared-rs-quotient-endpoints": "aa374a7eead4813f889b96d555d404bb51c848af",
}
GUARD_FIXTURE_BLOBS = {
    "guard-brace-continue": "fa9dd0394a3ef08f0ecb4ff010e94cc72a859126",
    "guard-brace-failure": "f4cdcada6b147c77a1f0f6ae6469a31ee44f2603",
    "guard-keyword-continue": "82a2afa93e827f387407d0530febf328254599dc",
    "guard-keyword-failure": "13f41e961534f8b93895c224b04df77feb286793",
    "guard-canonical-scalar": "e2344e360ac643e25df7ca14eb01432929cecbe5",
}
TRAPS = (
    ("closed-match-default-subject-fault", "fnc main(a:int):int{return match Integer.div_trunc(1,a) eq 0 over on _ -> 42 end;}", (0,), "i64 division by zero"),
    ("guard-nested-selected-overflow", "fnc main(x:int):int{guard x eq 1 {guard 9223372036854775807+x eq 0 {return 9;} return 7;} return 42;}", (2,), "i64 add overflow"),
    ("guard-nested-selected-divzero", "fnc main(x:int):int{guard x neq 0 {guard Integer.div_trunc(1,x) eq 0 {return 9;} return 7;} return 42;}", (0,), "i64 division by zero"),
    ("option-match-propagates-effect", "fnc value(a:int):Option<int>{return Some(Integer.div_trunc(84,a));} fnc main(a:int):int{return match<int> value(a) over on Some(n):int -> n, on None:int -> 42, end;}", (0,), "i64 division by zero"),
    ("result-match-arm-effect", "fnc main(a:int):int{return match<int> trap! (Integer.div_trunc(84,a)) over on Ok(n):int -> n, on Err():int -> Integer.div_trunc(1,a), end;}", (0,), "i64 division by zero"),
    ("result-match-uncaptured-subject", "fnc main(a:int):int{return match<int> Ok(Integer.div_trunc(84,a)) over on Ok(n):int -> n, on Err():int -> 42, end;}", (0,), "i64 division by zero"),
    ("division-zero", "fnc main(a:int,b:int):int{return Integer.div_trunc(a,b);}", (42,0), "i64 division by zero"),
    ("division-overflow", "fnc main(a:int,b:int):int{return Integer.div_trunc(a,b);}", (-9223372036854775808,-1), "i64 division overflow"),
    ("division-propagates", "fnc q(a:int,b:int):int{return Integer.div_trunc(a,b);} fnc wrap(a:int,b:int):int{return q(a,b)+9223372036854775807;} fnc main(a:int,b:int):int{return wrap(a,b);}", (42,0), "i64 division by zero"),
    ("division-left-error-first", "fnc main(a:int):int{return (Integer.div_trunc(1,a))+(9223372036854775807+1);}", (0,), "i64 division by zero"),
    ("overflow-add", "fnc plus(n:int):int{return n+1;}"
     " fnc main(n:int):int{return plus(n);}",
     (9223372036854775807,), "i64 add overflow"),
    ("overflow-mul", "fnc mul(n:int):int{return n*3;}"
     " fnc main(n:int):int{return mul(n);}",
     (9223372036854775807,), "i64 mul overflow"),
    ("overflow-sub", "fnc main(n:int):int{return n-1;}",
     (-9223372036854775808,), "i64 sub overflow"),
    ("logical-and-evaluates-rhs", "fnc main(a:int):int{return a eq 1 && 9223372036854775807+a eq 0 ? 7 : 42;}",
     (1,), "i64 add overflow"),
    ("logical-or-evaluates-rhs", "fnc main(a:int):int{return a eq 0 || 9223372036854775807+a eq 0 ? 7 : 42;}",
     (1,), "i64 add overflow"),
    ("bool-xor-eager-rhs", "fnc main(a:int):int{return Xor(true,9223372036854775807+a eq 0) ? 42 : 7;}",
     (1,), "i64 add overflow"),
    ("bool-xor-eager-lhs", "fnc main(a:int):int{return Xor(9223372036854775807+a eq 0,false) ? 42 : 7;}",
     (1,), "i64 add overflow"),
    ("bool-xor-left-before-right", "fnc main(a:int):int{return Xor(9223372036854775807+a eq 0,9223372036854775807*a*2 eq 0) ? 42 : 7;}",
     (1,), "i64 add overflow"),
    ("unbounded-recursion", "fnc always(n:int):int{return always(n);}"
     " fnc main(n:int):int{return always(n);}",
     (1,), "call depth exceeded"),
)
INVALID = (
    ("unicode-not-int", "fnc main():int{if ¬1 then return 42; fi return 0;}", "condition_not_bool"),
    ("unicode-not-dead-rhs-type", "fnc main():int{if false && ¬1 then return 42; fi return 0;}", "condition_not_bool"),
    ("unicode-not-postfix", "fnc main():int{if true¬ then return 42; fi return 0;}", "invalid character"),
    ("unicode-not-composite", "fnc main():int{if true ¬eq false then return 42; fi return 0;}", "invalid character"),
    ("unicode-unbound", "fnc main():int{return 未定義;}", "unknown parameter"),
    ("unicode-duplicate", "fnc main(int α,int α):int{return α;}", "invalid or duplicate parameter"),
    ("early-return-int-condition", "fnc main():int{if 1 then return 42; fi return 0;}", "condition_not_bool"),
    ("early-return-missing-continuation", "fnc main():int{if true then return 42; fi}", "unexpected token"),
    ("early-return-bool-arm", "fnc main():int{if true then return false; fi return 0;}", "Boolean is not an int"),
    ("early-return-missing-fi", "fnc main():int{if true then return 42; return 0;}", "unexpected token"),
    ("named-dual-duplicate-reverse", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(a=4,a:2);}", "duplicate argument binding"),
    ("named-dual-positional-collision-equals", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(4,a=2);}", "duplicate argument binding"),
    ("named-dual-unknown-equals", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(z=2,a:4);}", "unknown named argument"),
    ("named-dual-positional-after-equals", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(a=4,2);}", "positional argument cannot follow"),
    ("named-dual-case-mismatch-equals", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(A=4,b:2);}", "unknown named argument"),
    ("named-duplicate", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(a:4,a=2);}", "duplicate argument binding"),
    ("named-unknown", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(z:2,a=4);}", "unknown named argument"),
    ("named-positional-after", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(a:4,2);}", "positional argument cannot follow"),
    ("named-pair", "fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(a:=4,b=2);}", "Pair expressions are unsupported"),
    ("named-shadow", "fnc f(a:int,b:int):int{return a*10+b;} fnc main(f:int):int{return f(a:4,b=2);}", "named callable target shadowed"),
    ("integer-and-bool", "fnc main():int{return 1 & false;}", "Boolean is not an int"),
    ("integer-and-equality-precedence", "fnc main():int{return 12 & 10 eq 8;}", "Boolean is not an int"),
    ("integer-and-double-separated", "fnc main():int{return 12 & & 10;}", "expected callable expression"),
    ("wide-entry", "fnc main(a:int,b:int,c:int,d:int,e:int):int{return e;}", "function parameter budget exceeded"),
    ("wide-helper", "fnc f(a:int,b:int,c:int,d:int,e:int,f:int,g:int,h:int,i:int):int{return i;} fnc main():int{return 42;}", "function parameter budget exceeded"),
    ("wide-call", "fnc f(a:int,b:int,c:int,d:int,e:int,f:int,g:int,h:int):int{return h;} fnc main():int{return f(1,2,3,4,5,6,7,8,9);}", "call argument budget exceeded"),
    ("result-match-duplicate", "fnc main():int{return match<int> Ok(42) over on Ok(n):int -> n, on Ok(m):int -> m, end;}", "duplicate Result match arm"),
    ("result-match-wildcard-scope", "fnc main():int{return match<int> Ok(42) over on Ok(_):int -> _, on Err(_):int -> 0, end;}", "unknown parameter"),
    ("result-match-error-binding", "fnc main():int{return match<int> Ok(42) over on Ok(n):int -> n, on Err(e):int -> 0, end;}", "Err binding requires nominal Error payload lowering"),
    ("result-match-scope", "fnc main():int{return match<int> Ok(42) over on Ok(n):int -> n, on Err():int -> n, end;}", "unknown parameter"),
    ("result-match-wrong-family", "fnc main():int{return match<int> Some(42) over on Ok(n):int -> n, on Err():int -> 0, end;}", "Result match requires Result subject"),
    ("option-match-duplicate", "fnc main():int{return match<int> Some(42) over on Some(n):int -> n, on Some(m):int -> m, end;}", "duplicate Option match arm"),
    ("option-match-scope", "fnc main():int{return match<int> None over on Some(n):int -> n, on None:int -> n, end;}", "unknown parameter"),
    ("option-match-not-callable", "fnc main():int{return match<int> Some(42) over on Some(n):int -> n(), on None:int -> 0, end;}", "Option payload is not callable"),
    ("option-match-bool-arm", "fnc main():int{return match<int> Some(42) over on Some(n):int -> true, on None:int -> 0, end;}", "Boolean is not an int"),
    ("option-match-scalar-subject", "fnc main():int{return match<int> f() over on Some(n):int -> n, on None:int -> 0, end;} fnc f():int{return 42;}", "scalar Option call type mismatch"),
    ("nested-guard-fallthrough", "fnc main():int{guard true {guard false {return 7;}} return 42;}", "unexpected token"),
    ("nested-guard-bool-return", "fnc main():int{guard true {guard false {return true;} return 7;} return 42;}", "Boolean is not an int"),
    ("nested-guard-failure-no-return", "fnc main():int{guard true else guard false {} return 7; end return 42;}", "guard_failure_requires_return"),
    ("division-bool-left", "fnc main():int{return Integer.div_trunc(true,2);}", "Boolean is not an int"),
    ("division-bool-right", "fnc main():int{return Integer.div_trunc(2,false);}", "Boolean is not an int"),
    ("int-division-exact", "fnc main():int{return 84/2;}", "E_INT_DIVISION"),
    ("int-division-inexact", "fnc main():int{return 85/2;}", "E_INT_DIVISION"),
    ("int-division-zero", "fnc main():int{return 1/0;}", "E_INT_DIVISION"),
    ("int-division-params", "fnc main(a:int,b:int):int{return a/b;}", "E_INT_DIVISION"),
    ("int-division-unused-helper", "fnc main():int{return 42;} fnc h(a:int):int{return a/2;}", "E_INT_DIVISION"),
    ("int-division-untaken-arm", "fnc main(a:int):int{return a eq 0 ? 42 : 84/a;}", "E_INT_DIVISION"),
    ("div-trunc-shadow-function", "fnc main():int{return Integer.div_trunc(5,2);} fnc Integer(a:int):int{return a;}", "Integer intrinsic is shadowed"),
    ("div-trunc-one-operand", "fnc main():int{return Integer.div_trunc(5);}", "unexpected token"),
    ("logical-int-left", "fnc main():int{return 1 && true ? 42 : 7;}", "condition_not_bool"),
    ("logical-int-right", "fnc main():int{return false && 1 ? 42 : 7;}", "condition_not_bool"),
    ("logical-or-int-right", "fnc main():int{return true || 1 ? 42 : 7;}", "condition_not_bool"),
    ("logical-bool-return", "fnc main():int{return true && false;}", "Boolean is not an int"),
    ("guard-int-condition", "fnc main():int{guard 1 {return 0;} return 42;}", "condition_not_bool"),
    ("guard-int-second-check", "fnc main():int{guard false, 1 else return 0; end return 42;}", "condition_not_bool"),
    ("guard-fallthrough", "fnc main():int{guard false {} return 42;}", "guard_failure_requires_return"),
    ("guard-break", "fnc main():int{guard false else break; end return 42;}", "guard_failure_requires_return"),
    ("guard-throw", "fnc main():int{guard false {throw 1;} return 42;}", "guard_failure_requires_return"),
    ("guard-void-return", "fnc main():int{guard false {return;} return 42;}", "expected callable expression"),
    ("guard-bool-return", "fnc main():int{guard false {return true;} return 42;}", "Boolean is not an int"),
    ("guard-missing-tail", "fnc main():int{guard true {return 1;}}", "unexpected token"),
    ("guard-wrong-closer", "fnc main():int{guard true else return 1; fi return 42;}", "unexpected token"),
    ("guard-reserved-formal", "fnc helper(guard:int):int{return 42;} fnc main():int{return 42;}", "reserved predicate word"),
    ("bool-xor-mixed", "fnc main():int{return Xor(true,1) ? 42 : 7;}", "Boolean Xor requires two bool operands"),
    ("bool-xor-arity", "fnc main():int{return Xor(true) ? 42 : 7;}", "Boolean Xor requires two bool operands"),
    ("bool-xor-shadow-function", "fnc main():int{return Xor(true,false) ? 42 : 7;} fnc Xor(a:int,b:int):int{return a+b;}", "Boolean Xor intrinsic is shadowed"),
    ("bool-xor-shadow-formal", "fnc main(Xor:int):int{return Xor(true,false) ? 42 : 7;}", "Boolean Xor intrinsic is shadowed"),
    ("bool-xor-symbolic", "fnc main():int{return true ^^ false ? 42 : 7;}", "Boolean is not an int"),
    ("integer-xor-mixed", "fnc main():int{return 1 ^^ false;}", "Boolean is not an int"),
    ("integer-xor-equality-precedence", "fnc main():int{return 11 ^^ 4 eq 15 ? 42 : 7;}", "Boolean is not an int"),
    ("integer-xor-spaced", "fnc main():int{return 11 ^ ^ 4;}", "single caret is only a return statement"),
    ("integer-xor-infix-caret", "fnc main():int{return 11 ^ 4;}", "single caret is only a return statement"),
    ("closed-match-missing-inner", "pub fnc main(): int { val int result = match true over on true -> { val int nested = match false over on true -> { return 42; } end; return nested; } on false -> { return 7; } end; return result; }", "nonexhaustive Boolean match"),
    ("closed-match-wrong-inner", "pub fnc main(): int { val int result = match true over on true -> { val int nested = match false over on true -> { return false; } on false -> { return 7; } end; return nested; } on false -> { return 3; } end; return result; }", "Boolean is not an int"),
    ("closed-match-mutable-prefix", "fnc main():int{return match true over on true -> { let int local = 7; return local; } on false -> 0 end;}", "unexpected token"),
    ("closed-match-const-nonint", "fnc main():int{return match true over on true -> { const bool local = true; return local; } on false -> 0 end;}", "unexpected token"),
    ("closed-match-const-wrong-init", "fnc main():int{return match true over on true -> { const int local = true; return local; } on false -> 0 end;}", "Boolean is not an int"),
    ("closed-match-const-duplicate", "fnc main():int{return match true over on true -> { const int local = 7; val int local = 9; return local; } on false -> 0 end;}", "invalid or duplicate match arm int local"),
    ("closed-match-after-default", "fnc main():int{return match true over on _ -> 7, on true -> 42 end;}", "unreachable Boolean match arm"),
    ("closed-match-after-cover", "fnc main():int{return match true over on false -> 7, on true -> 42, on _ -> 0 end;}", "unreachable Boolean match arm"),
    ("closed-match-single-expression", "fnc main():int{return match true over on true -> 42 end;}", "nonexhaustive Boolean match"),
    ("closed-match-default-type", "fnc main():int{return match true over on true -> 42, on _ -> false end;}", "Boolean is not an int"),
    ("closed-match-duplicate", "pub fnc main(): int { return match true over on true -> { return 42; } on true -> { return 7; } end; }", "duplicate Boolean match arm"),
    ("integer-condition", "fnc main():int{return if 1 then 2 else 3 fi;}", "condition_not_bool"),
    ("empty-arm", "fnc main():int{return true ? {} : 7;}", "E_VALUE_ARM"),
    ("bare-record-arm", "fnc main():int{return true ? {status:42} : 7;}", "E_VALUE_ARM"),
    ("implicit-arm-tail", "fnc main():int{return true ? {42} : 7;}", "E_VALUE_ARM"),
    ("arm-prefix-unsupported", "fnc main():int{return true ? {val x=42; return x;} : 7;}", "E_VALUE_ARM"),
    ("multiple-arm-results", "fnc main():int{return false ? 7 : {^ 42; ^ 7;};}", "E_VALUE_ARM"),
    ("integer-ternary", "fnc main():int{return 1 ? 2 : 3;}", "condition_not_bool"),
    ("integer-unless", "fnc main():int{return unless 1 then 2 else 3 fi;}", "condition_not_bool"),
    ("bool-return", "fnc main():int{return true;}", "Boolean is not an int"),
    ("bool-arithmetic", "fnc main():int{return true+1;}", "Boolean is not an int"),
    ("bool-ordered", "fnc main():int{return true<false ? 2 : 3;}", "Boolean is not an int"),
    ("mixed-equality", "fnc main():int{return true eq 1 ? 2 : 3;}", "comparison operand type mismatch"),
    ("bool-arg", "fnc f(n:int):int{return n;} fnc main():int{return f(true);}", "Boolean is not an int"),
    ("bool-arm", "fnc main():int{return true ? false : 3;}", "Boolean is not an int"),
    ("negated-missing-fi", "fnc main():int{return unless true then 2 else 3;}", "expected callable expression"),
    ("missing-fi", "fnc main():int{return if true then 2 else 3;}", "expected callable expression"),
    ("nested-missing-fi", "fnc main():int{return if true then 2 else if false then 3 else 4 fi;}", "expected callable expression"),
    ("neq-boundary", "fnc main():int{return 1 !equation 2 ? 3 : 4;}", "invalid character"),
    ("unreachable-type-error", "fnc hidden():int{return true;} fnc main():int{return 42;}", "Boolean is not an int"),
    ("wrong-arity", "fnc f(n:int):int{return n;} fnc main():int{return f(1,2);}", "function arity mismatch"),
    ("unknown-target", "fnc main():int{return absent(1);}", "unknown function"),
    ("unreachable-invalid", "fnc bad():int{return absent();} fnc main():int{return 1;}", "unknown function"),
    ("duplicate-name", "fnc f():int{return 1;} fnc f():int{return 2;} fnc main():int{return 1;}", "duplicate function"),
    ("unknown-param", "fnc main():int{return oops;}", "unknown parameter"),
    ("unsupported-loop", "fnc main():int{return while 1 then 2;}", "unknown parameter"),
)
DRIVER = r"""#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern int64_t oresforge_entry(PARAMS);
struct result_pair { int64_t value; uint64_t status; };
struct outcome { int64_t value; uint64_t tag; uint64_t effect; };
extern void oresforge_entry_effect(EFFECT_PARAMS);
extern struct result_pair oresforge_entry_checked(PARAMS);
int main(int argc,char **argv) {
 int checked = argc>1 && strcmp(argv[1],"--checked")==0;
 int effect = argc>1 && strcmp(argv[1],"--effect")==0;
 int sequence = argc>1 && strcmp(argv[1],"--sequence")==0;
 if (checked || effect || sequence) { --argc; ++argv; }
 if (sequence) {
  /* Each group of COUNT arguments is one call; all calls share this process. */
  if (COUNT==0 || argc<2) return 2;
  for (int first=1; first<argc; first+=COUNT) {
   int64_t v[4]={0,0,0,0};
   (void)v;
   if (argc-first<COUNT) return 2;
   for (int i=0;i<COUNT;i++) {
    char *end=0;errno=0;
    const long long val=strtoll(argv[first+i],&end,10);
    if(errno||!*argv[first+i]||*end)return 3;
    v[i]=(int64_t)val;
   }
   const struct result_pair result=oresforge_entry_checked(ARGS);
   if(printf("%" PRId64 " %" PRIu64 "\n",result.value,result.status)<0)return 4;
  }
  return fflush(stdout)==0?0:5;
 }
 if (argc!=COUNT+1)return 2;
 int64_t v[4]={0,0,0,0};
 (void)v; /* zero-argument native entries do not consume the array */
 for(int i=0;i<COUNT;i++){
  char *end=0;errno=0;
  const long long val=strtoll(argv[i+1],&end,10);
  if(errno||!*argv[i+1]||*end)return 3;
  v[i]=(int64_t)val;
 }
 if (effect) {
  struct outcome result={-1,UINT64_MAX,UINT64_MAX};
  oresforge_entry_effect(EFFECT_ARGS);
  for (int iteration=0; iteration<8; ++iteration) {
   struct outcome again={-1,UINT64_MAX,UINT64_MAX};
   oresforge_entry_effect(REPEAT_ARGS);
   if (again.value!=result.value || again.tag!=result.tag || again.effect!=result.effect) return 6;
  }
  if(printf("%" PRId64 " %" PRIu64 " %" PRIu64 "\n",result.value,result.tag,result.effect)<0)return 4;
  return fflush(stdout)==0?0:5;
 }
 if (checked) {
  const struct result_pair result=oresforge_entry_checked(ARGS);
  /* Repeated invocation in the same process must not retain error state. */
  for (int iteration=0; iteration<8; ++iteration) {
   const struct result_pair again=oresforge_entry_checked(ARGS);
   if (again.value!=result.value || again.status!=result.status) return 6;
  }
  if(printf("%" PRId64 " %" PRIu64 "\n",result.value,result.status)<0)return 4;
  return fflush(stdout)==0?0:5;
 }
 const int64_t result=oresforge_entry(ARGS);
 if(printf("%" PRId64 "\n",result)<0)return 4;
 return fflush(stdout)==0?0:5;
}
"""

def execute(args,cwd,timeout=10):
    # Do not create large core files for deliberate SIGILL depth/overflow tests.
    def limits():
        import resource
        resource.setrlimit(resource.RLIMIT_CORE,(0,0))
    return subprocess.run(args,cwd=cwd,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE,timeout=timeout,check=False,
                          preexec_fn=limits)

def require(value,message):
    if not value:raise RuntimeError(message)

def build(compiler,cc,root,label,source,param_count,result_entry=False,option_entry=False):
    file=root/"entry.atto"
    file.write_bytes((source if source.endswith("\n") else source+"\n").encode("utf8"))
    emit=execute([compiler,"emit-call-asm","x86_64",str(file)],root)
    require(emit.returncode==0 and not emit.stderr,
            "emit failed "+label+": "+emit.stderr.decode(errors="replace"))
    asm=emit.stdout.decode("ascii")
    require("  call .Lores_fn_" in asm or "call ." not in asm,
            "native call syntax invalid in "+label)
    require(".Lores_depth:" in asm and ".Lores_return_effect:" in asm and ".Lores_return_variant:" in asm and
            len(asm)<5000000,"no bounded native call frame "+label)
    (root/"entry.s").write_text(asm,encoding="ascii")
    signature=", ".join("int64_t" for _ in range(param_count)) or "void"
    arguments=", ".join("v[%d]"%i for i in range(param_count))
    driver=DRIVER
    if result_entry or option_entry:
        symbol="oresforge_entry_option" if option_entry else "oresforge_entry_result"
        other="oresforge_entry_result" if option_entry else "oresforge_entry_option"
        require(".globl "+symbol+"\n" in asm and
                ".globl "+other+"\n" not in asm and
                ".globl oresforge_entry\n" not in asm and
                ".globl oresforge_entry_checked\n" not in asm,
                "tagged entry must not expose an incompatible ABI "+label)
        driver=driver.replace("extern int64_t oresforge_entry(PARAMS);","")
        driver=driver.replace("oresforge_entry_checked",symbol)
        driver=driver.replace("const int64_t result=oresforge_entry(ARGS);","const int64_t result=0;")
    effect_params="struct outcome *"+(", "+signature if param_count else "")
    suffix=", "+arguments if param_count else ""
    driver=driver.replace("EFFECT_PARAMS",effect_params).replace("EFFECT_ARGS","&result"+suffix).replace("REPEAT_ARGS","&again"+suffix)
    driver=driver.replace("PARAMS",signature).replace("COUNT",str(param_count)).replace("ARGS",arguments)
    (root/"driver.c").write_text(driver,encoding="ascii")
    executable=root/"native"
    link=execute([cc,"-std=c11","-Wall","-Wextra","-Werror",
                  str(root/"driver.c"),str(root/"entry.s"),"-o",str(executable)],root)
    require(link.returncode==0,"link failed "+label+": "+link.stderr.decode(errors="replace"))
    return file,executable,asm

def verify_shared_debit(compiler, cc, root):
    corpus = (Path(__file__).resolve().parent.parent /
              "contracts/atto-xo-checked-debit-v1/cases.tsv").read_bytes()
    blob = hashlib.sha1(b"blob " + str(len(corpus)).encode("ascii") +
                        b"\0" + corpus).hexdigest()
    require(blob == "6831dbd0c18eeaa2078fa5f3e324d0f88b40771e",
            "shared debit corpus drift")
    cases = {
        "normal": ("42", None),
        "control": ("43", None),
        "max-valid": ("42", None),
        "fee-overflow": ("overflow", b"i64 add overflow"),
        "notional-overflow": ("overflow", b"i64 mul overflow"),
        "overflow-cancel": ("overflow", b"i64 add overflow"),
        "overflow-dead-result": ("overflow", b"i64 mul overflow"),
    }
    seen = set()
    values = overflows = 0
    for line in corpus.decode("utf8").splitlines():
        fields = line.split("|")
        require(len(fields) == 8, "malformed debit corpus row")
        label, expected, _, _, _, _, _, source = fields
        require(label in cases and label not in seen, "unexpected debit case " + label)
        seen.add(label)
        outcome, diagnostic = cases[label]
        require(expected == outcome, "debit oracle drift " + label)
        file, exe, asm = build(compiler, cc, root, label, source, 0)
        require(file.read_bytes() == (source + "\n").encode("utf8"),
                "guest bytes changed " + label)
        require("  call .Lores_fn_" in asm, "missing real debit call " + label)
        host = execute([compiler, "run-calls", str(file)], root)
        native = execute([str(exe)], root)
        checked = execute([str(exe), "--checked"], root)
        if diagnostic is None:
            value = (outcome + "\n").encode("ascii")
            require((host.returncode, host.stdout, host.stderr) == (0, value, b""),
                    "debit interpreter value mismatch " + label)
            require((native.returncode, native.stdout, native.stderr) == (0, value, b""),
                    "debit native value mismatch " + label)
            require((checked.returncode, checked.stdout, checked.stderr) ==
                    (0, (outcome + " 0\n").encode("ascii"), b""),
                    "debit checked value mismatch " + label)
            values += 1
        else:
            require(host.returncode == 1 and host.stdout == b"" and diagnostic in host.stderr,
                    "debit interpreter overflow mismatch " + label)
            require(native.returncode == -signal.SIGILL and native.stdout == b""
                    and native.stderr == b"", "debit native trap mismatch " + label)
            require((checked.returncode, checked.stdout, checked.stderr) ==
                    (0, b"0 65537\n", b""), "debit checked fault mismatch " + label)
            overflows += 1
    require(seen == set(cases) and (values, overflows) == (3, 4),
            "incomplete shared debit execution")
    print("ATTO_XO_DEBIT_NATIVE_PASS values=3 overflow=4")
    return values, overflows

def main():
    a=argparse.ArgumentParser()
    a.add_argument("--compiler",required=True)
    opts=a.parse_args()
    require(sys.platform.startswith("linux") and platform.machine().lower() in ("x86_64","amd64"),
            "native call proof requires Linux x86-64")
    compiler=str(Path(opts.compiler).resolve(strict=True))
    cc=shutil.which("cc")
    require(bool(cc),"C linker missing")
    positives=negatives=0
    with tempfile.TemporaryDirectory(prefix="oresforge-native-calls-") as tmp:
        root=Path(tmp)
        debit_values, debit_overflows = verify_shared_debit(compiler, cc, root)
        positives += debit_values
        negatives += debit_overflows
        for label,kind,source,cases in EFFECT_CASES:
            count=len(cases[0])-3
            require(0<=count<=4 and all(len(row)==count+3 for row in cases),
                    "malformed effect vector arity "+label)
            file,exe,_=build(compiler,cc,root,label,source,count,
                             result_entry=kind=="result",option_entry=kind=="option")
            for row in cases:
                inp=row[:-3]
                expected=(" ".join(map(str,row[-3:]))+"\n").encode()
                host=execute([compiler,"run-effect-calls",str(file),*map(str,inp)],root)
                native=execute([str(exe),"--effect",*map(str,inp)],root)
                require((host.returncode,host.stdout,host.stderr)==(0,expected,b""),
                        "effect host mismatch "+label+"/"+repr(inp))
                require((native.returncode,native.stdout,native.stderr)==(0,expected,b""),
                        "effect native mismatch "+label+"/"+repr(inp))
                if row[-1]!=0 and kind!="int":
                    legacy=execute([str(exe),"--checked",*map(str,inp)],root)
                    require(legacy.returncode==-signal.SIGILL and not legacy.stdout,
                            "escaping effect must not become a tagged return "+label)
                if label.startswith("gradual-"):
                    pins={
                        "gradual-add":"7a5e699f38ea0d8b0d29636d203ae9390d818063fc590c8ce3adcb4a702b8570",
                        "gradual-subtract":"2a3750957741f172e60a9318691a379850b061d39d92fb5a044350625a662e8f",
                        "gradual-multiply":"daf102366f2bf8241498ee05ccf819c4cb6cda446996df0871321619fddd55d0",
                        "gradual-intermediate":"7f1d18d4959efef754424d1884e81a3483a77938a0d5a37b5ea402e49582a0d9",
                    }
                    digest=hashlib.sha256(file.read_bytes()).hexdigest()
                    require(digest==pins[label], "native source hash mismatch "+label)
                    print(f"GRADUAL_FORGE_NATIVE fixture={label[8:]} source_sha256={digest} outcome={row[-3]}:{row[-2]}:{row[-1]}")
                positives+=1
        for label,source,cases in OPTION_CASES:
            count=len(cases[0])-2
            file,exe,_=build(compiler,cc,root,label,source,count,option_entry=True)
            for row in cases:
                inp=row[:-2]
                expected=(str(row[-2])+" "+str(row[-1])+"\n").encode()
                host=execute([compiler,"run-option-calls",str(file),*map(str,inp)],root)
                native=execute([str(exe),"--checked",*map(str,inp)],root)
                require((host.returncode,host.stdout,host.stderr)==(0,expected,b""),
                        "scalar Option host mismatch "+label)
                require((native.returncode,native.stdout,native.stderr)==(0,expected,b""),
                        "scalar Option native mismatch "+label)
                for mode in ("run-calls","run-result-calls"):
                    wrong=execute([compiler,mode,str(file),*map(str,inp)],root)
                    require(wrong.returncode==1 and not wrong.stdout,
                            "Option must not leak through wrong typed host API")
                positives+=1
        for label,source,diagnostic in OPTION_INVALID:
            file=root/"option-invalid.atto"
            file.write_text(source+"\n",encoding="utf8")
            failure=execute([compiler,"emit-call-asm","x86_64",str(file)],root)
            require(failure.returncode==1 and not failure.stdout and diagnostic.encode() in failure.stderr,
                    "invalid Option emitted assembly "+label+": "+failure.stderr.decode(errors="replace"))
            negatives+=1
        for label,source,cases in RESULT_CASES:
            count=len(cases[0])-2
            file,exe,_=build(compiler,cc,root,label,source,count,result_entry=True)
            for row in cases:
                inp=row[:-2]
                expected=(str(row[-2])+" "+str(row[-1])+"\n").encode()
                host=execute([compiler,"run-result-calls",str(file),*map(str,inp)],root)
                native=execute([str(exe),"--checked",*map(str,inp)],root)
                require((host.returncode,host.stdout,host.stderr)==(0,expected,b""),
                        "scalar trap host mismatch "+label)
                require((native.returncode,native.stdout,native.stderr)==(0,expected,b""),
                        "scalar trap native mismatch "+label)
                wrong=execute([compiler,"run-calls",str(file),*map(str,inp)],root)
                require(wrong.returncode==1 and not wrong.stdout and b"requires run-result-calls" in wrong.stderr,
                        "Result must not leak through scalar host API")
                positives+=1
        for label,kind,source,rows in SEQUENCE_CASES:
            count=len(rows[0])-2
            require(0<count<=4 and all(len(row)==count+2 for row in rows),
                    "malformed sequence vector arity "+label)
            _,exe,_=build(compiler,cc,root,label,source,count,result_entry=kind=="result")
            expected="".join(str(row[-2])+" "+str(row[-1])+"\n" for row in rows).encode()
            native=execute([str(exe),"--sequence",*(str(value) for row in rows for value in row[:-2])],root)
            require((native.returncode,native.stdout,native.stderr)==(0,expected,b""),
                    "error state outlived its call "+label+": "+repr(native.stdout))
            positives+=len(rows)
        file,exe,_=build(compiler,cc,root,"trap-depth",
            "fnc recurse(n:int):int{return recurse(n);} fnc main(n:int):Result<int,Error>{return trap! recurse(n);}",
            1,result_entry=True)
        host=execute([compiler,"run-result-calls",str(file),"1"],root)
        native=execute([str(exe),"--checked","1"],root)
        require(host.returncode==1 and not host.stdout and b"call depth exceeded" in host.stderr,
                "trap must not swallow host depth fault")
        require(native.returncode==-signal.SIGILL and not native.stdout,
                "trap must not swallow native depth fault")
        negatives+=1
        for label,source,diagnostic in RESULT_INVALID:
            file=root/"result-invalid.atto"
            file.write_text(source+"\n",encoding="utf8")
            failure=execute([compiler,"emit-call-asm","x86_64",str(file)],root)
            require(failure.returncode==1 and not failure.stdout and diagnostic.encode() in failure.stderr,
                    "invalid Result emitted assembly "+label+": "+failure.stderr.decode(errors="replace"))
            negatives+=1
        for label,source,cases in POSITIVE:
            number=len(cases[0])-1
            file,exe,asm=build(compiler,cc,root,label,source,number)
            if label in GUARD_FIXTURE_BLOBS or label in SHARED_FIXTURE_BLOBS:
                data=file.read_bytes()
                blob=hashlib.sha1(b"blob "+str(len(data)).encode("ascii")+b"\0"+data).hexdigest()
                require(blob==({**GUARD_FIXTURE_BLOBS, **SHARED_FIXTURE_BLOBS})[label],"shared fixture drift "+label)
            if label in ("factorial","fibonacci","mutual","nested"):
                require(asm.count("  call .Lores_fn_")>=1,"missing real native call "+label)
            if label.startswith("integer-and-"):
                require("  andq " in asm,"missing native integer and instruction "+label)
            if label.startswith("integer-xor-"):
                require("  xorq " in asm,"missing native integer xor instruction "+label)
            if label in ("factorial","lazy"):
                require("  je .Lores_else_" in asm,"missing native lazy branch "+label)
            for row in cases:
                inp=row[:-1]
                expected=(str(row[-1])+"\n").encode()
                checked=execute([compiler,"run-calls",str(file),*map(str,inp)],root)
                native=execute([str(exe),*map(str,inp)],root)
                require((checked.returncode,checked.stdout,checked.stderr)==(0,expected,b""),
                        "interpreter returned wrong result "+label+"/"+repr(inp))
                require((native.returncode,native.stdout,native.stderr)==(0,expected,b""),
                        "native call returned wrong result "+label+"/"+repr(inp))
                native_checked=execute([str(exe),"--checked",*map(str,inp)],root)
                require((native_checked.returncode,native_checked.stdout,native_checked.stderr)==
                        (0,(str(row[-1])+" 0\n").encode(),b""),
                        "checked ABI success mismatch "+label+"/"+repr(inp))
                positives+=1
        for label,source,inp,diagnostic in TRAPS:
            file,exe,_=build(compiler,cc,root,label,source,len(inp))
            checked=execute([compiler,"run-calls",str(file),*map(str,inp)],root)
            require(checked.returncode==1 and checked.stdout==b"" and
                    diagnostic.encode() in checked.stderr,"interpreter failed to reject "+label)
            native=execute([str(exe),*map(str,inp)],root)
            require(native.returncode==-signal.SIGILL and native.stdout==b"",
                    "native overflow/depth failed to trap "+label+": "+str(native.returncode))
            native_checked=execute([str(exe),"--checked",*map(str,inp)],root)
            if diagnostic=="call depth exceeded":
                require(native_checked.returncode==-signal.SIGILL and native_checked.stdout==b"",
                        "depth must remain a non-arithmetic terminal fault")
            else:
                code=65538 if diagnostic=="i64 division by zero" else 65537
                require((native_checked.returncode,native_checked.stdout,native_checked.stderr)==
                        (0,("0 "+str(code)+"\n").encode(),b""),
                        "checked ABI failure identity mismatch "+label)
            negatives+=1
        for label,source,diagnostic in INVALID:
            file=root/"bad.atto"
            file.write_text(source+"\n",encoding="utf8")
            for command in ((compiler,"run-calls",str(file)),(compiler,"emit-call-asm","x86_64",str(file))):
                failure=execute(command,root)
                require(failure.returncode==1 and failure.stdout==b"" and
                        diagnostic.encode() in failure.stderr,
                        "semantic invalid case admitted or leaked output "+label)
            negatives+=1
        file=root/"unsupported.ores"
        file.write_text("fnc main():int{return 42;}\n",encoding="ascii")
        unsupported=execute([compiler,"emit-call-asm","arm64",str(file)],root)
        require(unsupported.returncode==1 and unsupported.stdout==b"" and
                b"currently supports x86_64 only" in unsupported.stderr,
                "ARM64 must fail explicitly, not produce wrong assembly")
    print(json.dumps({"kind":"forge-real-native-function-call-execution",
                      "arch":"x86_64","positives":positives,"negative_controls":negatives,
                      "native_interfunction_calls":True,"runtime_lazy_branch":True,
                      "bounded_recursion":True,"arm64_execution":False,
                      "self_hosted":False},sort_keys=True))

if __name__=="__main__":
    try:main()
    except (OSError,ValueError,RuntimeError,subprocess.TimeoutExpired,UnicodeError) as error:
        print("Native call proof FAILED: "+str(error),file=sys.stderr)
        sys.exit(1)
