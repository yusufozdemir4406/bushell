#include "bushell.h"

/* Helper to duplicate strings without -pedantic warnings */
static char *str_dup_ahmet(const char *s)
{
    if (!s) return NULL;
    size_t len = strlen(s);
    char *copy = malloc(len + 1);
    if (copy) {
        memcpy(copy, s, len + 1);
    }
    return copy;
}

/* Resolves or creates the redirection target file BEFORE executing the command */
static Node *prepare_redirection_target(const char *filepath, int append)
{
    if (!filepath || filepath[0] == '\0') return NULL;

    /* Trailing slash indicates a directory, which cannot be a redirection target */
    if (filepath[strlen(filepath) - 1] == '/') {
        return NULL;
    }

    Node *existing = resolve_path(filepath, 1);
    if (existing) {
        if (existing->type != NODE_FILE) {
            return NULL;
        }
        /* If '>' (overwrite), truncate immediately even if the command fails later */
        if (!append) {
            write_to_inode(existing->data.inode, "", 0, 0);
        }
        return existing;
    }

    char *filename = NULL;
    Directory *parent = resolve_parent_dir(filepath, &filename);
    if (!parent || !filename) {
        free(filename);
        return NULL;
    }

    /* Make sure no broken symlink or directory with the same name exists */
    if (find_entry_in_dir(parent, filename) != NULL) {
        free(filename);
        return NULL;
    }

    Node *new_node = create_file_in_dir(parent, filename);
    free(filename);
    if (new_node) {
        write_to_inode(new_node->data.inode, "", 0, 0);
    }
    return new_node;
}

/* Execute the parsed command and direct output to 'out' stream */
static void execute_command(int argc, char **argv, FILE *out)
{
    if (strcmp(argv[0], "pwd") == 0) {
        cmd_pwd(argc, argv, out);
    } else if (strcmp(argv[0], "cd") == 0) {
        cmd_cd(argc, argv);
    } else if (strcmp(argv[0], "ls") == 0) {
        cmd_ls(argc, argv, out);
    } else if (strcmp(argv[0], "tree") == 0) {
        cmd_tree(argc, argv, out);
    } else if (strcmp(argv[0], "mkdir") == 0) {
        cmd_mkdir(argc, argv);
    } else if (strcmp(argv[0], "touch") == 0) {
        cmd_touch(argc, argv);
    } else if (strcmp(argv[0], "ln") == 0) {
        cmd_ln(argc, argv);
    } else if (strcmp(argv[0], "rm") == 0) {
        cmd_rm(argc, argv);
    } else if (strcmp(argv[0], "echo") == 0) {
        cmd_echo(argc, argv, out);
    } else if (strcmp(argv[0], "cat") == 0) {
        cmd_cat(argc, argv, out);
    } else if (strcmp(argv[0], "du") == 0) {
        cmd_du(argc, argv, out);
    } else if (strcmp(argv[0], "cp") == 0) {
        cmd_cp(argc, argv);
    } else if (strcmp(argv[0], "mv") == 0) {
        cmd_mv(argc, argv);
    } else {
        print_error();
    }
}

int parse_and_execute(char *line)
{
    line[strcspn(line, "\r\n")] = '\0';
    if (line[0] == '\0') return 0;

    char *argv[LINE_BUF_SIZE];
    int argc = 0;
    char *ptr = line;

    while (*ptr != '\0') {
        while (*ptr == ' ' || *ptr == '\t') ptr++;
        if (*ptr == '\0') break;

        char token[LINE_BUF_SIZE];
        int t_idx = 0;
        int in_quote = 0;

        while (*ptr != '\0') {
            if (!in_quote && (*ptr == ' ' || *ptr == '\t')) break;

            if (*ptr == '"') {
                in_quote = !in_quote;
            } else if (*ptr == '\\') {
                ptr++;
                if (*ptr == '\0') {
                    break;
                }
                token[t_idx++] = *ptr;
            } else {
                token[t_idx++] = *ptr;
            }
            ptr++;
        }

        /* Unclosed quote check */
        if (in_quote) {
            for (int i = 0; i < argc; i++) free(argv[i]);
            print_error();
            return 0;
        }

        token[t_idx] = '\0';
        argv[argc++] = str_dup_ahmet(token);
    }
    argv[argc] = NULL;

    if (argc == 0) return 0;

    if (strcmp(argv[0], "exit") == 0) {
        for (int i = 0; i < argc; i++) free(argv[i]);
        return 1;
    }

    /* Check for redirection operators > and >> */
    int redir_idx = -1;
    int append = 0;
    int redir_count = 0;

    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], ">") == 0) {
            redir_idx = i;
            append = 0;
            redir_count++;
        } else if (strcmp(argv[i], ">>") == 0) {
            redir_idx = i;
            append = 1;
            redir_count++;
        }
    }

    if (redir_count > 1) {
        print_error();
        for (int i = 0; i < argc; i++) free(argv[i]);
        return 0;
    }

    if (redir_idx != -1) {
        /* Redirection operator cannot be at the start, and must have exactly 1 target file */
        if (redir_idx == 0 || redir_idx + 2 != argc) {
            print_error();
            for (int i = 0; i < argc; i++) free(argv[i]);
            return 0;
        }

        char *target_file = argv[redir_idx + 1];

        /* Resolve/create target file BEFORE executing the command (using current cwd) */
        Node *target_node = prepare_redirection_target(target_file, append);
        if (!target_node) {
            print_error();
            for (int i = 0; i < argc; i++) free(argv[i]);
            return 0;
        }

        /* Capture command output into a temporary stream */
        FILE *tmp = tmpfile();
        if (!tmp) {
            print_error();
            for (int i = 0; i < argc; i++) free(argv[i]);
            return 0;
        }

        char *saved_redir = argv[redir_idx];
        argv[redir_idx] = NULL;

        execute_command(redir_idx, argv, tmp);

        argv[redir_idx] = saved_redir;

        /* Read captured output from tmpfile and write to target_node's inode */
        fflush(tmp);
        long sz = ftell(tmp);
        if (sz < 0) sz = 0;
        rewind(tmp);

        if (sz > 0) {
            char *buf = malloc((size_t)sz + 1);
            if (buf) {
                size_t read_bytes = fread(buf, 1, (size_t)sz, tmp);
                buf[read_bytes] = '\0';
                write_to_inode(target_node->data.inode, buf, read_bytes, append);
                free(buf);
            }
        }
        fclose(tmp);
    } else {
        execute_command(argc, argv, stdout);
    }

    for (int i = 0; i < argc; i++) free(argv[i]);
    return 0;
}

void cmd_echo(int argc, char **argv, FILE *out)
{
    for (int i = 1; i < argc; i++) {
        fprintf(out, "%s", argv[i]);
        if (i + 1 < argc) {
            fprintf(out, " ");
        }
    }
    fprintf(out, "\n");
}

void cmd_cat(int argc, char **argv, FILE *out)
{
    if (argc != 2) {
        print_error();
        return;
    }

    Node *n = resolve_path(argv[1], 1);
    if (!n || n->type != NODE_FILE || !n->data.inode) {
        print_error();
        return;
    }

    if (n->data.inode->content && n->data.inode->size > 0) {
        fwrite(n->data.inode->content, 1, n->data.inode->size, out);
        /* Ensure output ends with a newline if content does not already have one */
        if (n->data.inode->content[n->data.inode->size - 1] != '\n') {
            fprintf(out, "\n");
        }
    }
}

void cmd_du(int argc, char **argv, FILE *out)
{
    if (argc != 2) {
        print_error();
        return;
    }

    Node *n = resolve_path(argv[1], 1);
    if (!n || n->type != NODE_FILE || !n->data.inode) {
        print_error();
        return;
    }

    fprintf(out, "%zu\t%s\n", n->data.inode->size, argv[1]);
}

void cmd_cp(int argc, char **argv)
{
    if (argc != 3) {
        print_error();
        return;
    }

    /* Resolve source file (follow symlinks to regular file) */
    Node *src_node = resolve_path(argv[1], 1);
    if (!src_node || src_node->type != NODE_FILE || !src_node->data.inode) {
        print_error();
        return;
    }

    /* Also get the unfollowed source node to keep its original entry name if copying into a dir */
    Node *src_entry = resolve_path(argv[1], 0);
    const char *orig_name = src_entry ? src_entry->name : src_node->name;

    Directory *dest_parent = NULL;
    char *dest_name = NULL;

    size_t dlen = strlen(argv[2]);
    int dest_trailing_slash = (dlen > 0 && argv[2][dlen - 1] == '/');

    /* If destination is an existing directory, copy inside it keeping source's name */
    Node *dest_check = resolve_path(argv[2], 1);
    if (dest_check && dest_check->type == NODE_DIR) {
        dest_parent = dest_check->data.dir_ref;
        dest_name = str_dup_ahmet(orig_name);
    } else if (dest_trailing_slash) {
        /* Trailing slash on a non-existent or non-directory destination is an error */
        print_error();
        return;
    } else {
        dest_parent = resolve_parent_dir(argv[2], &dest_name);
    }

    if (!dest_parent || !dest_name) {
        free(dest_name);
        print_error();
        return;
    }

    Node *existing = find_entry_in_dir(dest_parent, dest_name);
    if (existing) {
        /* Follow symlink if destination is an existing symlink to a regular file */
        Node *resolved_dest = existing;
        if (existing->type == NODE_SYMLINK) {
            char *full_dest = malloc(strlen(argv[2]) + strlen(dest_name) + 2);
            if (full_dest) {
                resolved_dest = resolve_path(argv[2], 1);
                free(full_dest);
            }
        }
        if (!resolved_dest || resolved_dest->type != NODE_FILE) {
            free(dest_name);
            print_error();
            return;
        }
        /* Copying onto the same file or onto a hard link of the same file is an error */
        if (resolved_dest == src_node || resolved_dest->data.inode == src_node->data.inode) {
            free(dest_name);
            print_error();
            return;
        }
        /* Overwrite existing regular file's content */
        const char *data = src_node->data.inode->content ? src_node->data.inode->content : "";
        write_to_inode(resolved_dest->data.inode, data, src_node->data.inode->size, 0);
        free(dest_name);
        return;
    }

    Node *new_node = create_file_in_dir(dest_parent, dest_name);
    free(dest_name);
    if (!new_node) {
        print_error();
        return;
    }

    if (src_node->data.inode->content && src_node->data.inode->size > 0) {
        write_to_inode(new_node->data.inode, src_node->data.inode->content, src_node->data.inode->size, 0);
    }
}

void cmd_mv(int argc, char **argv)
{
    if (argc != 3 || argv[1][0] == '\0' || argv[2][0] == '\0') {
        print_error();
        return;
    }

    size_t slen = strlen(argv[1]);
    int src_trailing_slash = (slen > 1 && argv[1][slen - 1] == '/');

    /* Find source parent and node without following the last symlink */
    char *src_name = NULL;
    Directory *src_parent = resolve_parent_dir(argv[1], &src_name);
    if (!src_parent || !src_name) {
        free(src_name);
        print_error();
        return;
    }

    size_t src_idx = 0;
    Node *src_node = NULL;
    for (size_t i = 0; i < src_parent->entry_count; i++) {
        if (strcmp(src_parent->entries[i]->name, src_name) == 0) {
            src_node = src_parent->entries[i];
            src_idx = i;
            break;
        }
    }
    free(src_name);

    if (!src_node || (src_trailing_slash && src_node->type != NODE_DIR)) {
        print_error();
        return;
    }

    Directory *dest_parent = NULL;
    char *dest_name = NULL;

    size_t dlen = strlen(argv[2]);
    int dest_trailing_slash = (dlen > 1 && argv[2][dlen - 1] == '/');

    /* If destination is an existing directory, move inside it keeping source's name */
    Node *dest_check = resolve_path(argv[2], 1);
    if (dest_check && dest_check->type == NODE_DIR) {
        dest_parent = dest_check->data.dir_ref;
        dest_name = str_dup_ahmet(src_node->name);
    } else if (dest_trailing_slash && src_node->type != NODE_DIR) {
        /* Cannot rename a file with a trailing slash if destination dir does not exist */
        print_error();
        return;
    } else {
        dest_parent = resolve_parent_dir(argv[2], &dest_name);
    }

    if (!dest_parent || !dest_name) {
        free(dest_name);
        print_error();
        return;
    }

    /* Prevent moving root, current working directory, an ancestor of cwd, or a dir into itself */
    if (src_node->type == NODE_DIR) {
        Directory *src_dir = src_node->data.dir_ref;
        if (src_dir == root_dir) {
            free(dest_name);
            print_error();
            return;
        }
        Directory *anc = cwd;
        while (anc) {
            if (anc == src_dir) {
                free(dest_name);
                print_error();
                return;
            }
            anc = anc->parent;
        }
        Directory *check = dest_parent;
        while (check) {
            if (check == src_dir) {
                free(dest_name);
                print_error();
                return;
            }
            check = check->parent;
        }
    }

    /* Check if an entry with dest_name already exists in dest_parent */
    size_t dest_idx = 0;
    Node *dest_existing = NULL;
    for (size_t i = 0; i < dest_parent->entry_count; i++) {
        if (strcmp(dest_parent->entries[i]->name, dest_name) == 0) {
            dest_existing = dest_parent->entries[i];
            dest_idx = i;
            break;
        }
    }

    if (dest_existing) {
        /* Moving onto the exact same entry or disallowed types -> error */
        if (dest_existing == src_node || src_node->type == NODE_DIR || dest_existing->type == NODE_DIR) {
            free(dest_name);
            print_error();
            return;
        }
        /* Replace the destination regular file or symlink entry */
        if (dest_existing->type == NODE_FILE && dest_existing->data.inode) {
            dest_existing->data.inode->ref_count--;
            if (dest_existing->data.inode->ref_count == 0) {
                free(dest_existing->data.inode->content);
                free(dest_existing->data.inode);
            }
        } else if (dest_existing->type == NODE_SYMLINK) {
            free(dest_existing->data.target_path);
        }
        free(dest_existing->name);
        free(dest_existing);

        /* Remove dest_existing from dest_parent->entries */
        for (size_t i = dest_idx; i + 1 < dest_parent->entry_count; i++) {
            dest_parent->entries[i] = dest_parent->entries[i + 1];
        }
        dest_parent->entry_count--;
        if (dest_parent->entry_count == 0) {
            free(dest_parent->entries);
            dest_parent->entries = NULL;
        }

        /* If src_parent == dest_parent and dest_idx < src_idx, src_idx shifted left by 1 */
        if (src_parent == dest_parent && dest_idx < src_idx) {
            src_idx--;
        }
    }

    /* If moving within the same directory, just update the name */
    if (src_parent == dest_parent) {
        free(src_node->name);
        src_node->name = dest_name;
        if (src_node->type == NODE_DIR) {
            free(src_node->data.dir_ref->name);
            src_node->data.dir_ref->name = str_dup_ahmet(dest_name);
        }
        return;
    }

    /* Moving to a different directory: remove from src_parent */
    for (size_t i = src_idx; i + 1 < src_parent->entry_count; i++) {
        src_parent->entries[i] = src_parent->entries[i + 1];
    }
    src_parent->entry_count--;
    if (src_parent->entry_count == 0) {
        free(src_parent->entries);
        src_parent->entries = NULL;
    }

    /* Add to dest_parent and update pointers */
    Node **new_entries = realloc(dest_parent->entries, sizeof(Node *) * (dest_parent->entry_count + 1));
    if (!new_entries) {
        free(dest_name);
        print_error();
        return;
    }
    dest_parent->entries = new_entries;
    dest_parent->entries[dest_parent->entry_count++] = src_node;

    free(src_node->name);
    src_node->name = dest_name;
    src_node->parent = dest_parent;

    if (src_node->type == NODE_DIR) {
        src_node->data.dir_ref->parent = dest_parent;
        free(src_node->data.dir_ref->name);
        src_node->data.dir_ref->name = str_dup_ahmet(dest_name);
    }
}