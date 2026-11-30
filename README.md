# bushell – an in-memory Unix-like shell in C

`bushell` is an interactive shell written in C that keeps a **virtual file system entirely in RAM** instead of touching the real disk. It reads commands line by line from `stdin`, builds and traverses an in-memory directory tree, and prints the results to `stdout`.

> CMPE 230 (Systems Programming) Assignment 1, Boğaziçi University – built as a two-person team using Git/GitHub branches and merges. Details of the design are in [`report/report.pdf`](report/report.pdf).

## Authors

- **Yusuf Özdemir** – file system core, path resolution, navigation and links (`src/yusuf.c`)
- **Ahmet Berat Özdemir** – input parser, redirection and file I/O commands (`src/ahmet.c`)

## Supported commands

| Group | Commands |
|-------|----------|
| Navigation & inspection | `pwd`, `cd`, `ls`, `tree` |
| Files & directories | `mkdir`, `touch`, `rm`, `ln` (hard and symbolic links) |
| Content & I/O | `echo`, `cat`, `du`, `cp`, `mv` |
| Redirection | `>` (overwrite), `>>` (append) |
| Session | `exit` |

Quoted arguments (`"..."`) and escape characters (`\`) are handled by the parser; invalid input prints `bushell: error`.

## Design

```
src/bushell.h   Shared structs (Node, Directory, Inode) and function declarations
src/main.c      Prompt / read / execute loop; frees everything on exit
src/yusuf.c     Tree management, path resolution (resolve_path, resolve_parent_dir), dir & link commands
src/ahmet.c     Line parser, redirection, echo / cat / du / cp / mv
```

- `Directory` keeps a dynamic array of `Node *` entries plus a parent pointer (so `cd ..` and `pwd` are simple).
- `Node` uses a **union** to hold exactly one payload: an `Inode *` for files, a `Directory *` for directories or a target path for symlinks.
- `Inode` stores the file content and a **reference count**, which is what makes hard links possible – several nodes can share one inode.
- All memory is allocated dynamically and released by `free_filesystem()`, so the program runs clean under Valgrind.

## Build & run

```bash
make            # builds ./bushell with gcc -Wall -Wextra -pedantic
./bushell
make clean
```

## Example

Input (one command per line):

```
mkdir docs
cd docs
echo "hello" > a.txt
ln a.txt b.txt
cat b.txt
cd ..
tree
exit
```

Output (the shell prints a `user@boun: <cwd>$ ` prompt before every command; it is omitted here):

```
hello
/
  docs/
    a.txt
    b.txt
```
