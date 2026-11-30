#ifndef BUSHELL_H
#define BUSHELL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE_BUF_SIZE 1024
#define MAX_SYMLINK_DEPTH 16

typedef enum {
    NODE_FILE,
    NODE_DIR,
    NODE_SYMLINK
} NodeType;

typedef struct Inode {
    char *content;
    size_t size;
    size_t ref_count;
} Inode;

typedef struct Directory Directory;

typedef struct Node {
    char *name;
    NodeType type;
    Directory *parent;
    union {
        Inode *inode;
        char *target_path;
        Directory *dir_ref;
    } data;
} Node;

struct Directory {
    char *name;
    Directory *parent;
    Node **entries;
    size_t entry_count;
};

/* Global File System Pointers (to be defined in yusuf.c) */
extern Directory *root_dir;
extern Directory *cwd;

/* =========================================================
 * Yusuf's functions (src/yusuf.c)
 * File System Core, Path Resolution, Navigation and Links
 * ========================================================= */
void init_filesystem(void);
void free_filesystem(void);
void print_prompt(void);
void print_error(void);

/* Path resolution helpers */
Node *resolve_path(const char *path, int follow_last_symlink);
Directory *resolve_parent_dir(const char *path, char **out_basename);
Node *find_entry_in_dir(Directory *dir, const char *name);
Node *create_file_in_dir(Directory *dir, const char *name);
void write_to_inode(Inode *inode, const char *data, size_t len, int append);

/* Yusuf's shell commands */
void cmd_pwd(int argc, char **argv, FILE *out);
void cmd_cd(int argc, char **argv);
void cmd_ls(int argc, char **argv, FILE *out);
void cmd_tree(int argc, char **argv, FILE *out);
void cmd_mkdir(int argc, char **argv);
void cmd_touch(int argc, char **argv);
void cmd_ln(int argc, char **argv);
void cmd_rm(int argc, char **argv);

/* =========================================================
 Ahmet's functions
 Parser, Redirection ve I/O - Coppy, Move, Echo, Cat, Du
 * ========================================================= */
int parse_and_execute(char *line);

void cmd_echo(int argc, char **argv, FILE *out);
void cmd_cat(int argc, char **argv, FILE *out);
void cmd_du(int argc, char **argv, FILE *out);
void cmd_cp(int argc, char **argv);
void cmd_mv(int argc, char **argv);

#endif /* BUSHELL_H */