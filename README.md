# sqlite-clone-c

[![CI](https://github.com/Goumboul/sqlite-clone-c/actions/workflows/ci.yml/badge.svg)](https://github.com/Goumboul/sqlite-clone-c/actions/workflows/ci.yml)

A small SQLite-like database written from scratch in C: a REPL, a tiny SQL front-end, a pager that persists 4 KB pages to disk, and a **B+ tree** that keeps rows sorted by primary key, with leaf and internal node splitting.

Built by following [Let's Build a Simple Database](https://cstack.github.io/db_tutorial/), then restructured into separate modules (REPL, query, table, pager, B-tree).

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

## Features

- `insert <id> <username> <email>` and `select`
- Data persisted to a single file, reloaded on the next start
- B+ tree indexed on `id`: binary search in leaves, sorted iteration through linked leaves
- Leaf **and** internal node splits, new root creation, multi-level trees
- Input validation: duplicate keys, negative ids, ids larger than `UINT32_MAX`, strings too long
- Meta-commands: `.btree` (print the tree), `.constants` (print the on-disk layout), `.exit`

## Architecture

```
 stdin ──▶ REPL (repl.c) ──▶ query compiler (query.c) ──▶ executor (query.c)
                                                              │
                                                              ▼
                                         table + cursor (table.c)
                                                              │
                                                              ▼
                                       B+ tree nodes (btree.c)
                                                              │
                                                              ▼
                                pager: 4 KB page cache (pager.c) ──▶ database file
```

| Module | Role |
|---|---|
| `repl.c` | Reads lines, prints the prompt |
| `query.c` | Parses statements, runs `insert` / `select`, handles meta-commands |
| `table.c` | Opens/closes the table, cursors to walk the rows |
| `btree.c` | Node layout, search, insertion, leaf and internal splits |
| `pager.c` | Loads pages from disk on demand, caches them, flushes on close |
| `row.c` | Serializes a row to and from its fixed-size binary form, describes its columns |
| `pragma.c` | Runs `PRAGMA` statements and prints their output |
| `btree/integrity.c` | Read-only walk of the whole tree, used by `PRAGMA integrity_check` |

### On-disk layout

Each page is 4096 bytes and holds one tree node.

- **Row**: `id` (4 B) + `username` (33 B) + `email` (256 B) = 293 B
- **Leaf node**: 14 B header (type, is_root, parent, num_cells, next_leaf) then cells of `key + row` (297 B) → **13 rows per leaf**
- **Internal node**: header (type, is_root, parent, num_keys, right_child) then `(child, key)` cells

Run `.constants` to print these values.

## PRAGMA

`PRAGMA` statements read information about the database file. The keyword and
the name are lowercase, like the other statements. A trailing `;` is optional.

```
db > pragma page_size;
4096
db > pragma page_count;
3
db > pragma table_info;
id|integer|4
username|text|33
email|text|256
db > pragma integrity_check;
ok
```

| Pragma | Output |
|---|---|
| `page_size` | Size of a page in bytes (`PAGE_SIZE`) |
| `page_count` | Number of pages the pager knows about. This is what `.exit` writes, so it matches the file size once the session ends. It can be larger than the file while rows are inserted but not yet flushed. |
| `table_info` | One line per column: `name\|type\|size in bytes`. Sizes come from the row macros in `row.h`. |
| `integrity_check` | `ok`, or one line per problem: `page N: <problem>` |

Writing a pragma (`pragma page_size = 8192;`) is parsed but not done yet: the
database answers `PRAGMA write is not implemented yet.` and the file is not
changed. An unknown name prints `Unknown pragma: <name>`.

### integrity_check

It walks the tree from the root and checks that:

- keys are strictly increasing inside each node
- a node holds no more cells than its type allows (13 leaf cells, 3 internal keys)
- each internal key equals the largest key of the child it separates
- every key lies within the range set by its parent
- every child page number is smaller than `page_count`
- every page is reached once (this stops a corrupt file from looping forever)
- every leaf is at the same depth
- each node has a known type

It only reads pages, so the file is byte-for-byte the same afterwards.

A corrupted copy of the database, with the first leaf's cell count set to 14:

```
db > pragma integrity_check;
page 1: 14 cells, maximum is 13
```

## Build and run

Requires `gcc` and `make` (Linux/macOS).

```sh
make           # build the db binary
./db mydb.db   # open (or create) a database file
```

Other targets: `make clean`, `make fclean`, `make re`.

## Tests

End-to-end tests in RSpec drive the binary through stdin and check its output: persistence, max-length strings, duplicate keys, invalid ids, tree structure after many inserts, ordering after random inserts.

```sh
bundle install
make test
```

## Limitations

This is a learning project, not a real database:

- One hardcoded table: `(id, username, email)`
- Only `insert` and full-table `select`: no `WHERE`, `UPDATE` or `DELETE`
- At most 100 pages (about 400 KB) per database file
- Internal nodes are capped at 3 keys so splits are easy to test
- No transactions, journal or concurrency: a crash before `.exit` can lose data

## What I learned

- Why databases think in fixed-size pages and how a pager caches them
- How a B+ tree stays balanced: splitting leaves, promoting keys, splitting internal nodes and growing a new root
- Laying out binary structures by hand with offsets instead of C structs
- Testing a C program end to end from the outside

## Ideas for later

- `DELETE` with node merging
- `select` with a `WHERE id = ...` that uses the tree instead of a full scan
- A rollback journal for crash safety
- Benchmark against SQLite
