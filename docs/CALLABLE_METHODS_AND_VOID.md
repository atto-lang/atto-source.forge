# `void`, `routine` and `mtd` in `run-calls` and `emit-call-asm`

Both commands use the callable compiler, `compiler/call_native.cpp`.

```atto
define class X as
end

routine hi(int a, b: bool) -> void {}
pub mtd (X self) pick(int a, int b) -> int { return a - b; }

pub fnc main(): int {
  val x = new X();
  hi(1, true);
  return x.pick(50, 8);
}
```

- `routine` declares the same kind of function as `fnc`.
- A `void` function may end without `return`, or use `return;` or `^;`. Its call
  is a statement. Using it as a value is an error.
- A statement call may also drop an `int` or `bool`. Its arithmetic faults still
  escape. Dropping a `Result` or `Option` is an error, because that would hide a
  failure.
- `mtd (X self) name(...)` and `mtd (self: X) name(...)` declare the same method,
  before or after its class and its callers. A method without `pub` can be called
  only by methods of its own class.
- `val x = new X();` names a receiver. It has no fields, so it has no storage and
  cannot be passed, returned or stored.

Not supported here, and refused:

- fields, in-class methods, inheritance or `mut self` in a program that has
  out-of-line methods. Classes with in-class methods keep their own, separate
  profile.
- two methods of one class with the same name, even with different parameters.
- a statement call inside a function that returns `bool`, `Result` or `Option`.
- a `void` `main`.
- `void`, `routine`, `mtd` and statement calls in the index commands, which have
  no way to record them.

`verification/callable_methods_and_void.py` checks these rules.
