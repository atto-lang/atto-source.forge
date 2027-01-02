# Native AOT preview

The opt-in command emits Linux System V AMD64 or AAPCS64 assembly. It parses
one native import and a single return call with two signed i64 literals or a Bytes parameter.
The package, symbol and lowercase SHA-256 must come from the trusted host.

```sh
oresforge --native-dep-v1 regular archive_store append_blocking "$hash" append.atto > guest.s
cc guest.s "$LLVM_REPO/native-deps/launch.c" -o guest
```

The emitter has no LLVM dependency. The C launcher is the common process ABI
from atto-source.llvm PR 2547. It rechecks the grant and replaces the guest
process with the trusted package manager. This mode is for regular hosted
builds only. Never give a tenant access to the executable, host arguments
or launcher. This hosted preview excludes sealed images and other targets.

Run sh tests/native_dependency.sh to exercise the independent compiler entry
point and check signed bounds, tenant rejection and the generated machine
call. Set ATTO_FORGE_DRIVER to the complete oresforge binary to exercise its
CLI. For the real database test, pass this same variable to check-persistent.sh
in atto-source.llvm. The driver emits assembly and rejects unsupported syntax
before execution. It does not parse general Atto programs or expose raw FFI.

### Binary input on Linux

```atto
import store from "native:archive_store";
pub fnc main(Bytes payload): int { return store.append_bytes_blocking(payload); }
```

Compile with the matching export and link against the updated launch.c.
From a trusted private working directory run the following command.

```sh
./guest regular archive_store append_bytes_blocking "$hash" "$manager" "$manifest" "$helper" "$store" 3 < three-bytes.bin
```

The final argument is the canonical decimal byte count (0 through 16777216).
The helper checks for exact input and EOF. The archive accepts up to 1 MiB.
The LLVM repository's native-deps/check-persistent.sh exercises fresh readers
and writers, including Forge when ATTO_FORGE_DRIVER is set.

## Native archive session preview

The opt-in Linux command accepts the ASCII subset of Node's archive-session-v1.
A scalar or raw byte grant cannot select this mode. Supply an independently
approved digest and trusted host arguments. Never expose the compiler flag or
the linked executable to a tenant. The tenant-only driver build refuses it.

```atto
import store from "native:archive_store";
pub fnc main(Bytes payload): int {
  const db = store.open_blocking();
  defer db.close();
  const stmt = db.prepare_verify_blocking();
  defer stmt.close();
  const int row = db.append_blocking(payload);
  return stmt.verify_blocking(row, payload);
}
```

Invoke the compiler with
`--native-session-v1 regular archive_store session_blocking HASH SOURCE.atto`.
Link the emitted object against the matching atto-source.llvm native-deps/launch.c
and its adjacent session.h. Run the linked executable from a private 0700 working
directory with arguments
`regular archive_store session_blocking HASH MANAGER MANIFEST HELPER STORE LENGTH`.
All four paths must be absolute. The installed archive_store image must support
the requested operations. Supply exactly LENGTH raw bytes (0 through 1048576)
on stdin followed by EOF. The executable prints one signed integer on success.

The compiled operation sequence includes at most 64 calls and a scalar result.
Only one statement can be live. Explicit closes and reverse-order scope cleanup
never replay a write. A deadline or broken worker stream can leave commit status
unknown. The Linux launcher uses one 15-second budget for input, calls and
teardown. Use sh native-deps/check-session-driver.sh for isolated driver tests
and atto-platform-conformance/native-session-v1 for the real SQLite worker.

### One-shot Bytes results

Linux x86-64 and AArch64 regular hosts can explicitly append the quoted signature
`'bytes->bytes'` after the source path to --native-dep-v1. This requires
a single Bytes argument and a Bytes return. The emitter tail-calls
atto_native_launch_buffer. Link the matching atto-source.llvm/native-deps/launch.c.
Use the absolute ABI 1.2 lock path before the length in the guest arguments
as documented by LLVM. The outer host must enforce a deadline and verify
both exit status and the complete length-prefixed binary response. See
atto-platform-conformance/native-buffer-v1. Tenant builds reject this path.
