# Experimental integer actor initialization

## Backend integration

The stage-0 actor compiler now emits a checked initializer from named projections. ScalarActor copies and releases the supplied vector and closes the mailbox on startup failure. The native startup and existing stage-0 regression suites passed. The caller still provides values in schema order and the receiver retains Forge stage-0 syntax.

Run from the checkout root.

```sh
bash verification/actor_startup.sh
```

## Initial experimental runner

Generated C++ drives ScalarActor through its initializer, mailbox, turn heap and retirement APIs.

From the repository root, run these commands with Node.js.

```sh
node compiler/actor-init/check.mjs
node compiler/actor-init/compile.mjs compiler/actor-init/snapshot.atto /tmp/worker-output
```

The output must be a new path. This emits intermediate source. Use the parity runner to compile, link and execute it. For restart.atto supply a third path containing a supervisor snapshot such as `{"seed":"40"}`.

The opt-in frontend accepts one schema with 1–256 required int fields, one immutable startup take, a single scalar assignment with up to 64 projections and up to 16 closed spawn sites. The caller supplies integer literals or statically known locals. The String message is unobserved. The second supported shape is the linked counter in restart.atto. No ambient inheritance, general closures, arbitrary handlers or production isolation guarantees. The default compiler entry point is unchanged. Isolated actors are unsupported.

See [the proposed contract](https://github.com/atto-lang/atto-spec/pull/1181) and [shared cases](https://github.com/atto-lang/atto-spec/pull/1182). The matching branch in atto-lang/atto-compilers-parity-testing is `feature/actor-init-int-v1`. Run `python3 actor-init/verify.py --targets forge` from that checkout with sibling repositories. The runner checks shared files for drift.
