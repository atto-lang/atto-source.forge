#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
compile() {
    "${CXX:-c++}" -I. -std=c++20 -Wall -Wextra -Werror tests/native_dependency_driver.cpp "$@"
}
compile -o "$tmp/driver"
compile -DATTO_TENANT_ONLY -o "$tmp/tenant"
driver=${ATTO_FORGE_DRIVER:-$tmp/driver}
hash=$(printf '%064d' 0)
input=$tmp/guest.atto
emit() { "$driver" --native-dep-v1 "$1" archive_store append_blocking "$hash" "$input"; }
reject() {
    if "$@" > "$tmp/rejected.s" 2>/dev/null; then exit 1; fi
    test ! -s "$tmp/rejected.s"
}
guest() {
    printf 'import db from "native:archive_store"; pub fnc main(): int { return db.append_blocking(%s); }\n' "$1" > "$input"
}
guest '4096, 3'
reject emit tenant
reject "$tmp/tenant" --native-dep-v1 regular archive_store append_blocking "$hash" "$input"
reject "$driver" --native-dep-v1 regular archive_store append_blocking "$hash" "$input" tenant
reject "$driver" --native-dep-v1 regular archive_store verify_blocking "$hash" "$input"
reject "$driver" --native-dep-v1 regular other append_blocking "$hash" "$input"
reject "$driver" --native-dep-v1 regular archive_store append_blocking bad "$input"
for args in '0,9223372036854775808' '-9223372036854775809,2' '3,4,5' '1__0,2' 'x,3'; do
    guest "$args"
    reject emit regular
done
guest '-9223372036854775808, 9_223_372_036_854_775_807'
emit regular > "$tmp/main.s"
cat > "$tmp/check.c" <<'C'
#include <stdint.h>
#include <string.h>
int atto_native_launch(int argc, char **argv, const char *package, const char *symbol,
                       const char *digest, int64_t a, int64_t b) {
    return !(argc == 2 && !strcmp(argv[1],"probe") && !strcmp(package,"archive_store")
        && !strcmp(symbol,"append_blocking") && strlen(digest)==64 && strspn(digest,"0")==64
        && a == INT64_MIN && b == INT64_MAX);
}
C
"${CC:-cc}" -std=c17 -Wall -Wextra -Werror "$tmp/main.s" "$tmp/check.c" -o "$tmp/guest"
"$tmp/guest" probe
bytes_source() {
    printf 'import db from "native:archive_store"; pub fnc main(%s): int { return db.sum(%s); }\n' "$1" "$2" > "$input"
}
bytes_emit() { "$driver" --native-dep-v1 "$1" archive_store sum "$hash" "$input"; }
for parameter in 'bytes payload' 'Bytes db' 'Bytes payload, Bytes other' 'Bytespayload' 'int payload' ''; do
    bytes_source "$parameter" payload
    reject bytes_emit regular
done
for argument in '' 'other' 'payload, payload' '1, 2' 'payload.length'; do
    bytes_source 'Bytes payload' "$argument"
    reject bytes_emit regular
done
bytes_source 'Bytes data' data
reject bytes_emit tenant
reject "$tmp/tenant" --native-dep-v1 regular archive_store sum "$hash" "$input"
bytes_emit regular > "$tmp/bytes.s"
cat > "$tmp/check-bytes.c" <<'C'
#include <string.h>
int atto_native_launch_bytes(int argc, char **argv, const char *package,
                             const char *symbol, const char *digest) {
    return !(argc == 2 && !strcmp(argv[1],"probe") && !strcmp(package,"archive_store")
        && !strcmp(symbol,"sum") && strlen(digest)==64 && strspn(digest,"0")==64);
}
C
"${CC:-cc}" -std=c17 -Wall -Wextra -Werror "$tmp/bytes.s" "$tmp/check-bytes.c" -o "$tmp/byte-guest"
"$tmp/byte-guest" probe

printf 'import codecs from "native:reverse"; pub fnc main(Bytes data): Bytes { return codecs.reverse_blocking(data); }\n' > "$input"
buffer_emit() {
    "$1" --native-dep-v1 "$2" reverse reverse_blocking "$hash" "$input" 'bytes->bytes'
}
reject buffer_emit "$tmp/tenant" regular
reject buffer_emit "$driver" tenant
buffer_emit "$driver" regular > "$tmp/buffer.s"
cat > "$tmp/check-buffer.c" <<'C'
#include <string.h>
int atto_native_launch_buffer(int argc, char **argv, const char *package,
                              const char *symbol, const char *digest) {
    return !(argc == 2 && !strcmp(argv[1],"probe") && !strcmp(package,"reverse")
        && !strcmp(symbol,"reverse_blocking") && strlen(digest)==64 && strspn(digest,"0")==64);
}
C
"${CC:-cc}" -std=c17 -Wall -Wextra -Werror "$tmp/buffer.s" "$tmp/check-buffer.c" -o "$tmp/buffer-guest"
"$tmp/buffer-guest" probe
