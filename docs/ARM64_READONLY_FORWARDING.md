# AArch64 execution qualification

Run the two canonical shared source fixtures as static AArch64 executables using QEMU user mode. Each host wrapper invokes the generated guest 1,000 times. Require the checked-overflow BRK path to produce SIGTRAP rather than returning a value. Retain x86-64 execution and assembly comparisons. This does not measure physical ARM performance or qualify general ownership lowering.
