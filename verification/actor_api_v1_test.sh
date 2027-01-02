#!/bin/sh
# Optional first argument is the shared actor-api-v1 fixture directory.
set -eu
[ "$#" -le 1 ] || exit 2
root=$(CDPATH='' cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
: "${CXX:=c++}"
sh "$root/verification/build_actor_api_v1.sh" "$work"
compiler="$work/forge-actor-api"
"$CXX" -std=c++20 -pthread -Wall -Wextra -Werror -I"$root" \
    "$root/verification/actor_api_v1_runtime.cpp" "$work"/*.o -o "$work/runtime"
"$work/runtime"

run() {
    sh "$root/verification/compile_actor_api_v1.sh" "$compiler" "$1" "$work/guest"
    status=0
    "$work/guest" > "$work/out" || status=$?
    test "$status" = "$2"
    printf '%s\n' "$2" | cmp - "$work/out"
    echo "PASS $(basename "$1") exit=$status"
}
reject() {
    status=0
    "$compiler" "$1" > "$work/out" 2> "$work/err" || status=$?
    test "$status" = 1
    test ! -s "$work/out"
    grep '^E_NOMINAL_SOURCE ' "$work/err" | grep -F "$2" >/dev/null || {
        cat "$work/err" >&2
        exit 1
    }
    echo "PASS $(basename "$1") rejected ($2)"
}

cat > "$work/offset.atto" <<'ATTO'
define class Point implements UnaryRequest<int> as
    pub val int distance;
end
define serial actor Shift receives Point sends int as
    mailbox{overflow: #reject, capacity: 2}
    receive(ActorMail<Point> item) -> void {
        item.reply(item.value.distance - 3).unwrap();
    }
end
pub susp fnc main() -> int {
    val pipe = await spawn Shift();
    val bad = await pipe.ask(new Point(12), timeout_ms: -1);
    if bad.is_ok() do return 1; fi
    val key = pipe.request(new Point(81));
    val other = pipe.ask(new Point(16), timeout_ms: 2147483647);
    val overflowed = await pipe.ask(new Point(5));
    if !overflowed.is_err() do return 2; fi
    val small = await other;
    val large = await key;
    val answer = await pipe.ask(new Point(large.unwrap() - small.unwrap()));
    stop! pipe;
    await pipe.get_done();
    return answer.unwrap();
}
ATTO
run "$work/offset.atto" 62
sed 's/distance - 3/distance + 5/' "$work/offset.atto" > "$work/shifted.atto"
run "$work/shifted.atto" 70
sed 's/await key/await other/' "$work/offset.atto" > "$work/reused.atto"
reject "$work/reused.atto" "outstanding request"
sed 's/Point(81)/Unknown(81)/' "$work/offset.atto" > "$work/nominal.atto"
reject "$work/nominal.atto" "request does not match"
sed 's/capacity: 2/capacity: 1025/' "$work/offset.atto" > "$work/limit.atto"
reject "$work/limit.atto" "E_MAILBOX"
sed 's/overflow: #reject, //' "$work/offset.atto" > "$work/missing.atto"
reject "$work/missing.atto" "E_MAILBOX"

cat > "$work/saturation.atto" <<'ATTO'
define serial actor Collect as
    mailbox{capacity: 1, overflow: #reject}
    receive(ActorMail<int> entry) -> void { return; }
end
pub susp fnc main() -> int {
    val box = await spawn Collect();
    val a = box.try_send_result(100);
    val b = box.try_send_result(200);
    if a.unwrap() != 0 do return 1; fi
    if b.is_ok() do return 2; fi
    stop! box;
    await box.get_done();
    return 97;
}
ATTO
run "$work/saturation.atto" 97

if [ "$#" -eq 1 ]; then
    for name in typed-ask correlated deadline stopped mailbox; do
        run "$1/$name.atto" 42
    done
    reject "$1/reject-bare-handler.atto" "ActorMail"
    reject "$1/reject-request-type.atto" "request does not match"
    reject "$1/reject-reply-type.atto" "got bool"
    reject "$1/reject-timeout-type.atto" "got bool"
    reject "$1/reject-timeout-positional.atto" "timeout_ms"
    reject "$1/reject-mailbox-zero.atto" "E_MAILBOX"
    reject "$1/reject-mailbox-duplicate.atto" "E_MAILBOX"
    reject "$1/reject-mailbox-drop.atto" "overflow"
    reject "$1/reject-mailbox-type.atto" "got bool"
    echo 'PASS 14 shared actor-api-v1 guests (5 native, 9 denials)'
fi
