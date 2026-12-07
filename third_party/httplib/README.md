# cpp-httplib

cpp-httplib **0.70.0** (2026-12-05), unmodified single header:

- Source: <https://github.com/yhirose/cpp-httplib/releases/tag/v0.70.0>
  (`httplib.h` and `LICENSE` from <https://raw.githubusercontent.com/yhirose/cpp-httplib/v0.70.0/>)
- SHA-256 of `httplib.h`: `afeedaf2711c84793bfd09c9a20abf1b67747163f9b0be72f860e93de8ddba55`
- License: MIT (see `LICENSE`)

Only `httplib.h` and `LICENSE` are kept. The project uses it header-only
through the `campusroute_httplib` interface target, with no TLS backend
(`CPPHTTPLIB_OPENSSL_SUPPORT` and the other TLS macros are not defined). Its
include directory is marked `SYSTEM` so its warnings stay out of the project's
warning flags. It links `Threads::Threads`, plus `ws2_32` on Windows.
