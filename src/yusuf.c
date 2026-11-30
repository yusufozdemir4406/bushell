#include "bushell.h"

Directory *root_dir = NULL;
Directory *cwd = NULL;

/* Helper function to copy strings since strdup gives warnings with -pedantic */
static char *str_duplicate(const char *s)
{
    if (!s) return NULL;
    size_t len = strlen(s);
    char *copy = malloc(len + 1);
    if (copy) {
        memcpy(copy, s, len + 1);
    }
    return copy;
}

void print_error(void)
{
    printf("bushell: error\n");
}

/* Initialize the root directory (/) when the shell starts */
void init_filesystem(void)
{
    root_dir = malloc(sizeof(Directory));
    root_dir->name = str_duplicate("/");
    root_dir->parent = NULL;
    root_dir->entries = NULL;
    root_dir->entry_count = 0;

    cwd = root_dir;
}

/* Recursively free all directories, nodes, and inodes before exiting */
static void free_directory_tree(Directory *dir)
{
    if (!dir) return;

    for (size_t i = 0; i < dir->entry_count; i++) {
        Node *node = dir->entries[i];
        if (!node) continue;

        if (node->type == NODE_DIR) {
            free_directory_tree(node->data.dir_ref);
        } else if (node->type == NODE_FILE) {
            if (node->data.inode) {
                /* Decrease ref_count and only free inode if no hard links are left */
                node->data.inode->ref_count--;
                if (node->data.inode->ref_count == 0) {
                    free(node->data.inode->content);
                    free(node->data.inode);
                }
            }
        } else if (node->type == NODE_SYMLINK) {
            free(node->data.target_path);
        }
        free(node->name);
        free(node);
    }
    free(dir->entries);
    free(dir->name);
    free(dir);
}

void free_filesystem(void)
{
    free_directory_tree(root_dir);
    root_dir = NULL;
    cwd = NULL;
}

/* Go up to root and print the directory names in order */
static void print_dir_path(Directory *dir, FILE *out)
{
    if (!dir || dir == root_dir) {
        return;
    }
    print_dir_path(dir->parent, out);
    fprintf(out, "/%s", dir->name);
}

void print_prompt(void)
{
    printf("user@boun: ");
    if (cwd == root_dir) {
        printf("/");
    } else {
        print_dir_path(cwd, stdout);
    }
    printf("$ ");
}

/* =========================================================
 * Helpers to find entries in directories and add new entries
 * ========================================================= */

Node *find_entry_in_dir(Directory *dir, const char *name)
{
    if (!dir || !name) return NULL;
    for (size_t i = 0; i < dir->entry_count; i++) {
        if (strcmp(dir->entries[i]->name, name) == 0) {
            return dir->entries[i];
        }
    }
    return NULL;
}

/* Dynamically grow the entries array by 1 using realloc and add the new node */
static int add_entry_to_dir(Directory *dir, Node *node)
{
    if (!dir || !node) return -1;
    Node **new_entries = realloc(dir->entries, sizeof(Node *) * (dir->entry_count + 1));
    if (!new_entries) return -1;

    dir->entries = new_entries;
    dir->entries[dir->entry_count] = node;
    dir->entry_count++;
    node->parent = dir;
    return 0;
}

/* =========================================================
 * PATH RESOLUTION
 * ========================================================= */

static Node *resolve_path_internal(Directory *base, const char *path, int follow_last_symlink, int depth)
{
    if (!path || path[0] == '\0' || depth > MAX_SYMLINK_DEPTH) {
        return NULL;
    }

    size_t len = strlen(path);
    int has_trailing_slash = (len > 1 && path[len - 1] == '/');

    /* If path starts with '/', start from root_dir, otherwise start from base (cwd) */
    Directory *curr_dir = (path[0] == '/') ? root_dir : base;
    char *path_copy = str_duplicate(path);
    if (!path_copy) return NULL;

    /* Split the path string by '/' into tokens */
    char *tokens[LINE_BUF_SIZE];
    int token_count = 0;
    char *p = path_copy;

    while (*p != '\0') {
        while (*p == '/') p++;
        if (*p == '\0') break;
        tokens[token_count++] = p;
        while (*p != '\0' && *p != '/') p++;
        if (*p == '/') {
            *p = '\0';
            p++;
        }
    }

    /* If the path was just "/", return a static wrapper node pointing to curr_dir */
    if (token_count == 0) {
        free(path_copy);
        static Node root_wrapper;
        root_wrapper.name = "/";
        root_wrapper.type = NODE_DIR;
        root_wrapper.parent = NULL;
        root_wrapper.data.dir_ref = curr_dir;
        return &root_wrapper;
    }

    Node *current_node = NULL;

    for (int i = 0; i < token_count; i++) {
        char *tok = tokens[i];
        int is_last = (i == token_count - 1);

        /* "." means stay in the current directory */
        if (strcmp(tok, ".") == 0) {
            if (is_last) {
                static Node dir_wrapper;
                dir_wrapper.name = curr_dir->name;
                dir_wrapper.type = NODE_DIR;
                dir_wrapper.parent = curr_dir->parent;
                dir_wrapper.data.dir_ref = curr_dir;
                current_node = &dir_wrapper;
            }
            continue;
        }

        /* ".." means go to the parent directory (if not already at root) */
        if (strcmp(tok, "..") == 0) {
            if (curr_dir->parent != NULL) {
                curr_dir = curr_dir->parent;
            }
            if (is_last) {
                static Node parent_wrapper;
                parent_wrapper.name = curr_dir->name;
                parent_wrapper.type = NODE_DIR;
                parent_wrapper.parent = curr_dir->parent;
                parent_wrapper.data.dir_ref = curr_dir;
                current_node = &parent_wrapper;
            }
            continue;
        }

        /* Search for the token name inside the current directory */
        Node *found = find_entry_in_dir(curr_dir, tok);
        if (!found) {
            free(path_copy);
            return NULL;
        }

        /* Follow symlink if it's in the middle of the path or if follow_last_symlink is 1 */
        if (found->type == NODE_SYMLINK && (!is_last || follow_last_symlink || has_trailing_slash)) {
            if (depth + 1 > MAX_SYMLINK_DEPTH) {
                free(path_copy);
                return NULL;
            }
            Directory *link_base = found->parent ? found->parent : curr_dir;
            Node *target = resolve_path_internal(link_base, found->data.target_path, 1, depth + 1);
            if (!target) {
                free(path_copy);
                return NULL;
            }
            found = target;
        }

        if (!is_last) {
            /* Intermediate parts of a path must be directories */
            if (found->type != NODE_DIR) {
                free(path_copy);
                return NULL;
            }
            curr_dir = found->data.dir_ref;
        } else {
            /* A trailing slash requires the resolved target to be a directory */
            if (has_trailing_slash && found->type != NODE_DIR) {
                free(path_copy);
                return NULL;
            }
            current_node = found;
        }
    }

    free(path_copy);
    return current_node;
}

Node *resolve_path(const char *path, int follow_last_symlink)
{
    return resolve_path_internal(cwd, path, follow_last_symlink, 0);
}

/* Finds the parent directory of a given path and extracts the last part (basename) */
Directory *resolve_parent_dir(const char *path, char **out_basename)
{
    if (!path || path[0] == '\0' || !out_basename) return NULL;
    *out_basename = NULL;

    char *copy = str_duplicate(path);
    if (!copy) return NULL;

    /* Remove trailing slashes like "/a/b/" */
    size_t len = strlen(copy);
    while (len > 1 && copy[len - 1] == '/') {
        copy[len - 1] = '\0';
        len--;
    }

    /* "/" alone doesn't have a valid basename to create or remove */
    if (strcmp(copy, "/") == 0) {
        free(copy);
        return NULL;
    }

    char *last_slash = strrchr(copy, '/');
    Directory *parent_dir = NULL;
    char *base_str = NULL;

    if (!last_slash) {
        /* No slash means the target is directly inside cwd */
        parent_dir = cwd;
        base_str = copy;
    } else if (last_slash == copy) {
        /* Something like "/file" means the parent is root_dir */
        parent_dir = root_dir;
        base_str = last_slash + 1;
    } else {
        /* Split into parent path and basename */
        *last_slash = '\0';
        base_str = last_slash + 1;
        Node *parent_node = resolve_path(copy, 1);
        if (!parent_node || parent_node->type != NODE_DIR) {
            free(copy);
            return NULL;
        }
        parent_dir = parent_node->data.dir_ref;
    }

    /* Basename cannot be empty, "." or ".." */
    if (base_str[0] == '\0' || strcmp(base_str, ".") == 0 || strcmp(base_str, "..") == 0) {
        free(copy);
        return NULL;
    }

    *out_basename = str_duplicate(base_str);
    free(copy);
    return parent_dir;
}

/* =========================================================
 * Creating files and writing to inodes
 * ========================================================= */

Node *create_file_in_dir(Directory *dir, const char *name)
{
    if (!dir || !name) return NULL;

    Inode *inode = malloc(sizeof(Inode));
    if (!inode) return NULL;
    inode->content = NULL;
    inode->size = 0;
    inode->ref_count = 1;

    Node *node = malloc(sizeof(Node));
    if (!node) {
        free(inode);
        return NULL;
    }
    node->name = str_duplicate(name);
    node->type = NODE_FILE;
    node->parent = dir;
    node->data.inode = inode;

    if (add_entry_to_dir(dir, node) != 0) {
        free(node->name);
        free(node);
        free(inode);
        return NULL;
    }
    return node;
}

/* Used by redirection (> and >>) and cp to write content into an inode */
void write_to_inode(Inode *inode, const char *data, size_t len, int append)
{
    if (!inode) return;

    if (!append) {
        free(inode->content);
        inode->content = NULL;
        inode->size = 0;
    }

    if (len == 0) {
        if (!inode->content) {
            inode->content = str_duplicate("");
        }
        return;
    }

    char *new_content = realloc(inode->content, inode->size + len + 1);
    if (!new_content) return;

    memcpy(new_content + inode->size, data, len);
    inode->size += len;
    new_content[inode->size] = '\0';
    inode->content = new_content;
}

/* =========================================================
 * Shell Commands (pwd, mkdir, touch, cd, ls, tree, ln, rm)
 * ========================================================= */

void cmd_pwd(int argc, char **argv, FILE *out)
{
    (void)argv;
    if (argc > 1) {
        print_error();
        return;
    }
    if (cwd == root_dir) {
        fprintf(out, "/\n");
    } else {
        print_dir_path(cwd, out);
        fprintf(out, "\n");
    }
}

void cmd_mkdir(int argc, char **argv)
{
    if (argc != 2) {
        print_error();
        return;
    }

    char *dirname = NULL;
    Directory *parent = resolve_parent_dir(argv[1], &dirname);
    if (!parent || !dirname) {
        free(dirname);
        print_error();
        return;
    }

    /* If a file or directory with the same name already exists, print error */
    if (find_entry_in_dir(parent, dirname) != NULL) {
        free(dirname);
        print_error();
        return;
    }

    Directory *new_dir = malloc(sizeof(Directory));
    new_dir->name = str_duplicate(dirname);
    new_dir->parent = parent;
    new_dir->entries = NULL;
    new_dir->entry_count = 0;

    Node *node = malloc(sizeof(Node));
    node->name = dirname; /* node->name takes ownership of dirname string */
    node->type = NODE_DIR;
    node->parent = parent;
    node->data.dir_ref = new_dir;

    add_entry_to_dir(parent, node);
}

void cmd_touch(int argc, char **argv)
{
    if (argc != 2 || argv[1][0] == '\0') {
        print_error();
        return;
    }

    size_t len = strlen(argv[1]);
    int trailing_slash = (argv[1][len - 1] == '/');

    /* Check if the path already resolves to an existing entry (including ., .., or dir/) */
    Node *resolved = resolve_path(argv[1], 0);
    if (resolved != NULL) {
        /* If trailing slash was given on a non-directory, resolve_path returns NULL,
         * so reaching here means it exists and is valid -> do nothing silently */
        return;
    }

    /* If it does not exist and ends with a slash (e.g. touch newfile/), it's an error */
    if (trailing_slash) {
        print_error();
        return;
    }

    char *filename = NULL;
    Directory *parent = resolve_parent_dir(argv[1], &filename);
    if (!parent || !filename) {
        free(filename);
        print_error();
        return;
    }

    /* If an entry (even a broken symlink) already exists with this name, do nothing */
    Node *existing = find_entry_in_dir(parent, filename);
    if (existing != NULL) {
        free(filename);
        return;
    }

    if (!create_file_in_dir(parent, filename)) {
        print_error();
    }
    free(filename);
}

void cmd_cd(int argc, char **argv)
{
    if (argc != 2) {
        print_error();
        return;
    }

    Node *target = resolve_path(argv[1], 1);
    if (!target || target->type != NODE_DIR) {
        print_error();
        return;
    }

    cwd = target->data.dir_ref;
}

/* Alphabetical comparison function for qsort */
static int compare_nodes(const void *a, const void *b)
{
    const Node *node_a = *(const Node * const *)a;
    const Node *node_b = *(const Node * const *)b;
    return strcmp(node_a->name, node_b->name);
}

void cmd_ls(int argc, char **argv, FILE *out)
{
    int show_all = 0;
    const char *target_path = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-a") == 0) {
            show_all = 1;
        } else if (argv[i][0] == '-') {
            /* Any other flag like ls -z is an error */
            print_error();
            return;
        } else if (target_path == NULL) {
            target_path = argv[i];
        } else {
            print_error();
            return;
        }
    }

    Directory *target_dir = cwd;
    if (target_path != NULL) {
        Node *n = resolve_path(target_path, 1);
        if (!n || n->type != NODE_DIR) {
            if (n && n->type != NODE_DIR) {
                if (n->type == NODE_SYMLINK) {
                    fprintf(out, "%s@\n", n->name);
                } else {
                    fprintf(out, "%s\n", n->name);
                }
                return;
            }
            print_error();
            return;
        }
        target_dir = n->data.dir_ref;
    }

    Node **sorted = NULL;
    if (target_dir->entry_count > 0) {
        sorted = malloc(sizeof(Node *) * target_dir->entry_count);
        if (!sorted) return;
        for (size_t i = 0; i < target_dir->entry_count; i++) {
            sorted[i] = target_dir->entries[i];
        }
        qsort(sorted, target_dir->entry_count, sizeof(Node *), compare_nodes);
    }

    /* In the output of ls -a, ./ and ../ always appear first with 1 space */
    if (show_all) {
        fprintf(out, "./ ../");
    }

    int printed_count = show_all ? 2 : 0;

    for (size_t i = 0; i < target_dir->entry_count; i++) {
        Node *n = sorted[i];
        if (!show_all && n->name[0] == '.') {
            continue;
        }

        if (printed_count > 0) {
            fprintf(out, " ");
        }

        if (n->type == NODE_DIR) {
            fprintf(out, "%s/", n->name);
        } else if (n->type == NODE_SYMLINK) {
            fprintf(out, "%s@", n->name);
        } else {
            fprintf(out, "%s", n->name);
        }
        printed_count++;
    }

    fprintf(out, "\n");
    free(sorted);
}

static void print_tree_recursive(Directory *dir, int depth, FILE *out)
{
    if (!dir || dir->entry_count == 0) return;

    Node **sorted = malloc(sizeof(Node *) * dir->entry_count);
    if (!sorted) return;
    for (size_t i = 0; i < dir->entry_count; i++) {
        sorted[i] = dir->entries[i];
    }
    qsort(sorted, dir->entry_count, sizeof(Node *), compare_nodes);

    for (size_t i = 0; i < dir->entry_count; i++) {
        Node *n = sorted[i];
        /* Print 2 spaces per depth level */
        for (int d = 0; d < depth; d++) {
            fprintf(out, "  ");
        }

        if (n->type == NODE_DIR) {
            fprintf(out, "%s/\n", n->name);
            print_tree_recursive(n->data.dir_ref, depth + 1, out);
        } else if (n->type == NODE_SYMLINK) {
            /* Do not recurse into symlinks, just print with '@' */
            fprintf(out, "%s@\n", n->name);
        } else {
            fprintf(out, "%s\n", n->name);
        }
    }

    free(sorted);
}

void cmd_tree(int argc, char **argv, FILE *out)
{
    (void)argv;
    if (argc > 1) {
        print_error();
        return;
    }

    if (cwd == root_dir) {
        fprintf(out, "/\n");
    } else {
        fprintf(out, "%s/\n", cwd->name);
    }

    print_tree_recursive(cwd, 1, out);
}

void cmd_ln(int argc, char **argv)
{
    if (argc == 3) {
        /* Hard link: ln <source> <target> (only allowed for regular files) */
        Node *src = resolve_path(argv[1], 0);
        if (!src || src->type != NODE_FILE) {
            print_error();
            return;
        }

        if (argv[2][0] != '\0' && argv[2][strlen(argv[2]) - 1] == '/') {
            print_error();
            return;
        }

        char *link_name = NULL;
        Directory *parent = resolve_parent_dir(argv[2], &link_name);
        if (!parent || !link_name) {
            free(link_name);
            print_error();
            return;
        }

        if (find_entry_in_dir(parent, link_name) != NULL) {
            free(link_name);
            print_error();
            return;
        }

        Node *node = malloc(sizeof(Node));
        node->name = link_name;
        node->type = NODE_FILE;
        node->parent = parent;
        node->data.inode = src->data.inode;
        src->data.inode->ref_count++;

        add_entry_to_dir(parent, node);
    } else if (argc == 4 && strcmp(argv[1], "-s") == 0) {
        /* Symbolic link: ln -s <target_path> <link_name> */
        const char *target_path = argv[2];
        const char *link_path = argv[3];

        if (link_path[0] != '\0' && link_path[strlen(link_path) - 1] == '/') {
            print_error();
            return;
        }

        char *link_name = NULL;
        Directory *parent = resolve_parent_dir(link_path, &link_name);
        if (!parent || !link_name) {
            free(link_name);
            print_error();
            return;
        }

        /* Relative targets are resolved relative to the directory containing the symlink */
        Node *target_node = resolve_path_internal(parent, target_path, 0, 0);
        if (!target_node || target_node->type != NODE_FILE) {
            free(link_name);
            print_error();
            return;
        }

        if (find_entry_in_dir(parent, link_name) != NULL) {
            free(link_name);
            print_error();
            return;
        }

        Node *node = malloc(sizeof(Node));
        node->name = link_name;
        node->type = NODE_SYMLINK;
        node->parent = parent;
        node->data.target_path = str_duplicate(target_path);

        add_entry_to_dir(parent, node);
    } else {
        print_error();
    }
}

void cmd_rm(int argc, char **argv)
{
    if (argc != 2 || argv[1][0] == '\0') {
        print_error();
        return;
    }

    size_t len = strlen(argv[1]);
    int trailing_slash = (argv[1][len - 1] == '/');

    char *entry_name = NULL;
    Directory *parent = resolve_parent_dir(argv[1], &entry_name);
    if (!parent || !entry_name) {
        free(entry_name);
        print_error();
        return;
    }

    /* Find the target node and its index inside the parent directory */
    size_t found_idx = 0;
    Node *target = NULL;
    for (size_t i = 0; i < parent->entry_count; i++) {
        if (strcmp(parent->entries[i]->name, entry_name) == 0) {
            target = parent->entries[i];
            found_idx = i;
            break;
        }
    }
    free(entry_name);

    if (!target) {
        print_error();
        return;
    }

    /* If path had a trailing slash, target must be a directory */
    if (trailing_slash && target->type != NODE_DIR) {
        print_error();
        return;
    }

    if (target->type == NODE_DIR) {
        Directory *dir_to_rm = target->data.dir_ref;
        /* Cannot remove root, current working directory, any ancestor of cwd, or non-empty dir */
        Directory *anc = cwd;
        while (anc) {
            if (anc == dir_to_rm) {
                print_error();
                return;
            }
            anc = anc->parent;
        }
        if (dir_to_rm == root_dir || dir_to_rm->entry_count > 0) {
            print_error();
            return;
        }
        free(dir_to_rm->entries);
        free(dir_to_rm->name);
        free(dir_to_rm);
    } else if (target->type == NODE_FILE) {
        if (target->data.inode) {
            target->data.inode->ref_count--;
            if (target->data.inode->ref_count == 0) {
                free(target->data.inode->content);
                free(target->data.inode);
            }
        }
    } else if (target->type == NODE_SYMLINK) {
        free(target->data.target_path);
    }

    free(target->name);
    free(target);

    /* Remove node from parent's entries array and shift remaining elements left */
    for (size_t i = found_idx; i + 1 < parent->entry_count; i++) {
        parent->entries[i] = parent->entries[i + 1];
    }
    parent->entry_count--;

    if (parent->entry_count == 0) {
        free(parent->entries);
        parent->entries = NULL;
    } else {
        Node **shrunk = realloc(parent->entries, sizeof(Node *) * parent->entry_count);
        if (shrunk) {
            parent->entries = shrunk;
        }
    }
}