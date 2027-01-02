# Serial integer actors on the native Forge runtime

The opt-in `--hosted-serial-actor-v1` compiler emits C++20 for a bounded, closed program. It uses the existing `ScalarActor` runtime and the hosted stdout capability. Ordinary scalar admission stays unchanged.

Save this example as `ledger.atto`.

```atto
define serial actor Ledger as
  state { let int balance = 10; }
  receive(ActorMail<int> item): void using state.read, state.write {
    val int delta = item.value;
    self.handle_state(critical-write |s| -> {
      s.balance = s.balance + delta;
    });
    stdio.println(self.handle_state(critical-read |s| -> s.balance));
    return;
  }
end

pub fnc main(): int {
  val a = spawn Ledger();
  val b = spawn Ledger();
  a.send(-2);
  b.send(13);
  a.send(5);
  return 0;
}
```

Run from the repository root with a C++20 compiler.

```sh
cmake -S . -B build
cmake --build build --target forge_scalar oresforge_scalar_actor
build/forge_scalar --hosted-serial-actor-v1 ledger.atto -o guest.cpp
c++ -std=c++20 -pthread -I. -Iinclude guest.cpp runtime/HostedStdout.cpp \
  build/liboresforge_scalar_actor.a -o guest
./guest
ctest --test-dir build -R '^hosted_serial_actor_v1$' --output-on-failure
```

A and B start with separate balances of 10. Both mailboxes receive messages before handlers run. This single-carrier driver dispatches one turn per send in program order and prints 8, 23, 13. A must process its own messages in order. A different scheduler may run B's handler before or after both A turns.

## Supported source and limits

- One serial actor type with one mutable `int` field initialized from a signed decimal literal. Each spawn gets its own protected field in an actor heap, a bounded FIFO and an independent runtime identity.
- A single `ActorMail<int>` receive handler returning `void`. A local `val int` can copy the payload before entering a guard. A write guard may assign the field using literals, payload locals, the field value and checked addition or subtraction. Expressions allow up to 32 operators. A read guard may supply a field snapshot to `stdio.println`. The two guard modes require their respective `using` declarations. A host call occurs after releasing the read loan.
- A straight-line `pub fnc main(): int` spawns at least one actor, sends signed integer literals to previously bound actors and returns a literal status from 0 through 63. No other producer can enqueue. Each FIFO has capacity equal to its destination's send count, with a minimum of one. All accepted messages drain before normal termination.
- The scalar lexer limits input to 16 KiB and 512 tokens. Unsupported syntax, undeclared effects, invalid bindings or out-of-range inputs fail before artifact publication. Checked overflow exits 70, actor runtime failure exits 73 and a rejected stdout record exits 74. A failed turn terminates the guest without replay.
- This path does not implement dynamic spawning, suspension, supervision or parallel dispatch.
