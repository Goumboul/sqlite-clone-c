# sqlite-clone-c

[![CI](https://github.com/Goumboul/sqlite-clone-c/actions/workflows/ci.yml/badge.svg)](https://github.com/Goumboul/sqlite-clone-c/actions/workflows/ci.yml)

I'm specializing in databases, and I wanted to know what actually happens under an `INSERT`. So I wrote a small SQLite-like database in C: a REPL, a pager that writes 4 KB pages to a file, and a B+ tree on the primary key.

It started from [cstack's tutorial](https://cstack.github.io/db_tutorial/). I rewrote it with my own names, split it into modules, then kept going after the tutorial ended: PRAGMAs, an integrity checker, a CI that runs everything under sanitizers, and a file format that no longer depends on the machine.

```
$ ./db mydb.db
db > insert 1 lucca lucca@example.com
Executed.
db > insert 2 eren eren@example.com
Executed.
db > select
(1, lucca, lucca@example.com)
(2, eren, eren@example.com)
Executed.
db > .btree
Tree:
- leaf (size 2)
  - 1
  - 2
db > .exit
```

## Past the tutorial

**`pragma integrity_check`** walks the whole tree without writing anything. Each node gets the key range its parent allows, and every key has to fit in it. It also checks cell counts, page numbers and leaf depth, and remembers the pages it has visited, so a corrupted file can't make it loop or crash.

```
db > pragma integrity_check;
page 1: 14 cells, maximum is 13
```

That output comes from a test that corrupts a copy of a database by hand. There are also `page_size`, `page_count` and `table_info`.

**Unaligned reads.** Node fields sit at offsets like 6 and 10, and the code read them through `uint32_t *` casts, which is undefined behaviour in C. UBSan reported 715 of them. Every access now goes through `read_u32` / `write_u32`. A database created before the fix is kept as a test fixture, and it still has to read back byte for byte.

**Endianness.** Integers are written little-endian, one byte at a time, so a file is the same on every machine. At `-O2` the read still compiles to a single `mov`.

**CI.** Every pull request builds with `-Werror` and runs the tests twice: once normally, once under ASan and UBSan, where any report fails the build. UBSan misses some forms of unaligned access, so a grep also blocks new `uint32_t *` casts.

## Build and test

```
make            # builds ./db
./db mydb.db    # opens or creates a database file

bundle install
make test       # end-to-end RSpec tests, driven through stdin
make asan       # same binary with ASan and UBSan
```

`.constants` prints the on-disk layout (293-byte rows, 13 rows per leaf).

## Using psql

`--serve` exposes the same table over the PostgreSQL wire protocol on `127.0.0.1`. The simple query protocol is implemented: `insert`, `select` and empty queries. There is no authentication, so any user name is accepted.

```
$ ./db --serve 25432 mydb.db &
$ psql -X -h 127.0.0.1 -p 25432 -U lucca -d lucca <<'SQL'
insert 1 lucca lucca@example.com;
insert 2 eren eren@example.com;
select;
insert 1 dup dup@example.com;
selec;
pragma page_size;
select;
SQL
INSERT 0 1
INSERT 0 1
 id | username |       email       
----+----------+-------------------
  1 | lucca    | lucca@example.com
  2 | eren     | eren@example.com
(2 rows)

ERROR:  duplicate key value violates unique constraint
ERROR:  syntax error
ERROR:  pragma is not supported over the wire
 id | username |       email       
----+----------+-------------------
  1 | lucca    | lucca@example.com
  2 | eren     | eren@example.com
(2 rows)
```

Errors carry a SQLSTATE: `23505` for a duplicate key, `42601` for a syntax error, `22001` and `22003` for values that do not fit, `54000` when the table is full, and `0A000` for pragmas and the extended query protocol, which are not supported. The connection stays open after an error. `id` is sent as `int8`, so keys up to `4294967295` come back unchanged; the other columns are `text`.

## Stopping the server

Pages are written to the file only when the table is closed. A clean stop does that: `SIGINT`, `SIGTERM` or `SIGHUP` drops any connected client, closes the table and exits with status 0. A crash or `kill -9` skips the close, so every row written since the last clean stop is lost.

```
$ kill -TERM $(pgrep -f 'db --serve')    # saves the data
$ kill -9 $(pgrep -f 'db --serve')       # loses the data since the last clean stop
```

## Limits

It's a learning project. One hardcoded table `(id, username, email)`, only `insert` and a full `select`, at most 100 pages per file, and no journal: a crash or `kill -9` loses everything since the last clean stop. Internal nodes are capped at 3 keys on purpose, so splits are easy to test.

## Next

`DELETE` with node merging, `select` with `WHERE id = ...` that uses the tree, and a rollback journal.
