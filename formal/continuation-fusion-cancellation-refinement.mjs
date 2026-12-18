// Bounded executable refinement model for continuation fusion and cancellation.
// Observable events include each task step, cancellation, completion and cleanup.
// A fused schedule is equivalent only if it preserves every cancellation poll.
const STAGES = 4;
const assert = (condition, message) => {
  if (!condition) throw new Error(message);
};
const encode = (events) => JSON.stringify(events);
function reference(cancelAt) {
  const out = [];
  for (let i = 0; i < STAGES; i += 1) {
    if (cancelAt === i) {
      out.push(`cancel@${i}`, "cleanup");
      return out;
    }
    out.push(`step${i}`);
  }
  if (cancelAt === STAGES) {
    out.push(`cancel@${STAGES}`, "cleanup");
    return out;
  }
  out.push("complete", "cleanup");
  return out;
}
function fused(cancelAt, pollMask = (1 << (STAGES + 1)) - 1) {
  const out = [];
  for (let i = 0; i < STAGES; i += 1) {
    const poll = (pollMask & (1 << i)) !== 0;
    if (poll && cancelAt === i) {
      out.push(`cancel@${i}`, "cleanup");
      return out;
    }
    out.push(`step${i}`);
  }
  const finalPoll = (pollMask & (1 << STAGES)) !== 0;
  if (finalPoll && cancelAt === STAGES) {
    out.push(`cancel@${STAGES}`, "cleanup");
    return out;
  }
  out.push("complete", "cleanup");
  return out;
}
function checkTrace(events, cancelAt) {
  const cleanup = events.filter((event) => event === "cleanup").length;
  assert(cleanup === 1, `cleanup exactly once for boundary ${cancelAt}`);
  if (cancelAt >= 0) {
    const cancel = events.indexOf(`cancel@${cancelAt}`);
    assert(cancel >= 0, `cancellation visible at boundary ${cancelAt}`);
    assert(cancel === events.length - 2, `no later effects after cancel ${cancelAt}`);
  } else {
    assert(events.includes("complete"), "uncancelled execution completes");
    assert(!events.some((event) => event.startsWith("cancel@")), "no spurious cancel");
  }
}
const boundaries = [-1, 0, 1, 2, 3, 4];
for (const cancelAt of boundaries) {
  const expected = reference(cancelAt);
  const actual = fused(cancelAt);
  assert(encode(actual) === encode(expected), `fused/reference trace mismatch at ${cancelAt}`);
  checkTrace(actual, cancelAt);
}
// Mutation: omit the cancellation poll immediately before stage 2.
// The exhaustive boundary set must expose this as a concrete trace difference.
// Independently exhaust every poll mask against every cancellation boundary.
let maskExecutions = 0, omittedPollWitnesses = 0;
for (let mask = 0; mask < (1 << (STAGES + 1)); mask++) {
  for (const boundary of boundaries) {
    const same = encode(fused(boundary, mask)) === encode(reference(boundary));
    const expectedSame = boundary < 0 || (mask & (1 << boundary)) !== 0;
    assert(same === expectedSame, "poll-mask refinement mismatch");
    maskExecutions++;
    if (!same) omittedPollWitnesses++;
  }
}
assert(maskExecutions === 192 && omittedPollWitnesses === 80, "poll-mask coverage drift");
const skipStage2 = ((1 << (STAGES + 1)) - 1) & ~(1 << 2);
const mutant = fused(2, skipStage2);
assert(encode(mutant) !== encode(reference(2)), "mutation witness: missing poll at boundary 2");
assert(mutant.includes("step2"), "mutant continues past the cancelled boundary");
assert(mutant.includes("complete"), "mutant incorrectly completes after cancellation");
// Cleanup mutations are independently observable.
const lostCleanup = reference(1).filter((event) => event !== "cleanup");
assert(lostCleanup.filter((event) => event === "cleanup").length !== 1, "mutation witness: lost cleanup");
const duplicateCleanup = [...reference(1), "cleanup"];
assert(duplicateCleanup.filter((event) => event === "cleanup").length !== 1, "mutation witness: duplicate cleanup");
console.log(JSON.stringify({
  stages: STAGES,
  cancellationBoundaries: boundaries.length - 1,
  executions: boundaries.length,
  traceAssertions: 3 * boundaries.length,
  mutationWitnesses: 3,
  maskExecutions,
  omittedPollWitnesses,
  result: "CONTINUATION_FUSION_CANCELLATION_REFINEMENT_PASS",
}));
