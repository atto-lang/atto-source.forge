# Hosted dual endpoint literal candidate

The existing explicit `--hosted-static-stdio-v1` AOT profile now accepts
`stdio.out.write_line("literal")`, `stdio.err.write_line("literal")` and
their canonical process aliases. Each line appends exactly one LF. This is
a closed, straight-line literal profile only, not general buffered method
lowering, checked dynamic arguments, or implicit parking. Existing
display-only generated ABI and raw-write rejections remain unchanged.

When endpoint syntax appears the generated native entry point requires
the host to provide `atto_host_stdout_record`, `atto_host_stderr_record`
(as used) and `atto_host_stdio_shutdown(int intended_status)`. Admission
callbacks must own/copy the complete record on success, reject without
false admission, and not block a scheduler carrier. Shutdown must seal
both endpoints, settle output and return the authorized exit disposition.
The generated entry point invokes shutdown even after admission failure
(status 74). A host missing the shutdown capability cannot link.

The compiler retains its existing aggregate 16 KiB literal cap and
64 KiB generated-source cap, plus a 1,024-record limit in endpoint mode.
The test-only provider uses bounded arrays, drains on normal root return,
and is not a reactor or production error-reporting implementation.
No dynamic pressure, cancellation, permission mediation beyond the
explicit host link capability, hard-real-time or zero-GC claim.
