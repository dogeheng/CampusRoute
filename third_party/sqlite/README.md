# SQLite amalgamation

SQLite **3.54.1** (2026-05-19), unmodified amalgamation:

- Source: <https://www.sqlite.org/2026/sqlite-amalgamation-3540100.zip>
- SHA3-256: `92281c86e2957f9b9305890f9ac04204caa7b677cc868dc326d942689df28e30`
- License: public domain (<https://sqlite.org/copyright.html>)

Only `sqlite3.c` and `sqlite3.h` are kept. The project builds them as a private
static library (`campusroute_sqlite`) with `SQLITE_THREADSAFE=1`,
`SQLITE_OMIT_LOAD_EXTENSION`, and `SQLITE_DQS=0`, so the storage layer links
directly without a system package or a runtime DLL lookup.
