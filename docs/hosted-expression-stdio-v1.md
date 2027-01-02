# Hosted integer expressions with standard output

The explicit `--hosted-expression-stdio-v1` option compiles a bounded Atto program to C++20. The generated guest computes its results and prints them at runtime. It calls the same `atto_host_stdout_record` provider as the literal-only display profile. The regular scalar compiler and `--hosted-static-stdio-v1` keep their existing admission rules.

```atto
fnc remaining(int start, int used): int {
  if used > start do
    return 0;
  fi
  return start - used;
}

pub fnc main(): int {
  val seats = 10;
  stdio.println(remaining(seats, 4));
  stdio.println(remaining(seats, 14));
  return 0;
}
```

Save the example as `seats.atto` and run these commands from the repository root. The guest prints 6 and 0 on separate lines.

```sh
cmake -S . -B build
cmake --build build --target forge_scalar
build/forge_scalar --hosted-expression-stdio-v1 seats.atto -o seats.cpp
c++ -std=c++20 -Iinclude seats.cpp runtime/HostedStdout.cpp -o seats
./seats
```

## Accepted programs

- Private integer functions precede the final zero-argument `main`. Calls take integer arguments and evaluate them from left to right. A function can call previously declared functions. The call graph is acyclic.
- Expressions allow decimal signed 64-bit integers, locals, calls, parentheses, checked negation, multiplication, addition and subtraction. A condition compares two expressions using `==`, `!=`, `<`, `<=`, `>` or `>=`.
- `val` bindings are immutable. Only `let` bindings accept `set name <- value;`. The type can be explicit or inferred. A binding introduced inside a branch or loop ends at that block. Shadowing is rejected.
- `if ... do ... else ... fi` supports an optional else branch. `while ... do ... done` evaluates the condition at every iteration. All function paths must return an integer. The host is responsible for limiting execution time.
- `stdio.println` accepts a single integer expression or quoted string literal. It emits one newline-terminated record. The provider must consume or copy the complete record synchronously. Link a custom provider to control output. The example provider writes the record to stdout and flushes before returning.
- The scalar lexer bounds source size to 16 KiB and 512 tokens. The profile limits block depth to 24, expression depth to 32 and generated source to 64 KiB. Unsupported inputs fail before publishing output.

The guest process returns the value of main for values from 0 through 63. It exits with status 70 on arithmetic overflow or an out-of-range main result, and 74 on provider failure. Earlier successful writes remain visible. A guest that uses no output needs no provider.

Run `bash tests/hosted_expression_stdio_v1.sh build/forge_scalar c++` to exercise the compiled guest, failed writes, overflow and invalid input.
