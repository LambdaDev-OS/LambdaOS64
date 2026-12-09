#include <stdbool.h>
#include <vfs.h>
#include <string.h>
#include <stdlib.h>
#include <colors.h>
#include <kprint.h>
#include <heap.h>
#include <tty.h>
#include <bootinfo.h>
#include <fb.h>

static filesystem_t* filesystems[MAX_FS];
static int fs_count = 0;

vfs_node_t* vfs_root = NULL;

void vfs_register(filesystem_t* fs) {
    if (fs_count < MAX_FS) {
        filesystems[fs_count++] = fs;
    }
}

static vfs_node_t* vfs_find_child(vfs_node_t* dir, const char* name) {
    if (!dir || !name) {
        return NULL;
    }

    vfs_node_t *child = dir->children;

    while (child) {
        if (strcmp(child->name, name) == 0) {
            return child;
        }

        child = child->next;
    }

    if (dir->fs && dir->fs->lookup) {
        return dir->fs->lookup(dir, name);
    }

    return NULL;
}

static void vfs_load_children(vfs_node_t *node) {
    if (!node || !node->is_dir) {
        return;
    }

    if (!node->fs || !node->fs->load_children) {
        return;
    }

    if (node->children) {
        return;
    }

    node->fs->load_children(node);
}

static void vfs_set_fs_recursive(vfs_node_t *node, filesystem_t *fs) {
    if (!node) {
        return;
    }

    node->fs = fs;

    for (vfs_node_t *child = node->children; child; child = child->next) {
        vfs_set_fs_recursive(child, fs);
    }
}

static vfs_node_t *vfs_find_path_no_load(const char *path) {
    if (!path || path[0] != '/' || !vfs_root) {
        return NULL;
    }

    char *copy = strdup(path);
    if (!copy) {
        return NULL;
    }

    vfs_node_t *current = vfs_root;
    char *token = strtok(copy, "/");

    while (token) {
        current = vfs_find_child(current, token);

        if (!current) {
            break;
        }

        token = strtok(NULL, "/");
    }

    kfree(copy);
    return current;
}

vfs_node_t* vfs_resolve_path(const char* path) {
    if (!path || path[0] != '/') {
        return NULL;
    }

    if (strcmp(path, "/") == 0) {
        return vfs_root;
    }

    char* copy = strdup(path);

    if (!copy) {
        return NULL;
    }

    vfs_node_t* current = vfs_root;

    char* token = strtok(copy, "/");

    while (token) {
        vfs_load_children(current);

        current = vfs_find_child(current, token);

        if (!current) {
            kfree(copy);
            return NULL;
        }

        token = strtok(NULL, "/");
    }

    kfree(copy);
    vfs_load_children(current);

    return current;
}

vfs_node_t* vfs_create_file(vfs_node_t *dir, const char* name) {
    return dir->fs->create_file(dir, name);
}

vfs_node_t* vfs_create_dir(vfs_node_t *dir, const char* name) {
    return dir->fs->create_dir(dir, name);
}

size_t vfs_read(vfs_node_t *node, void *buf, size_t len) {
    return node->fs->read(node, buf, len);
}

size_t vfs_write(vfs_node_t* node, const void *buf, size_t len) {
    return node->fs->write(node, buf, len);
}

bool vfs_delete(vfs_node_t *node) {
    if (!node || !node->parent || node->is_dir) {
        return false;
    }

    if (!node->fs || !node->fs->delete) {
        return false;
    }

    vfs_node_t *parent = node->parent;

    vfs_node_t **link = &parent->children;

    while (*link && *link != node) {
        link = &(*link)->next;
    }

    if (!*link) {
        return false;
    }

    if (!node->fs->delete(node)) {
        return false;
    }

    *link = node->next;

    kfree(node->name);
    kfree(node);

    return true;
}

vfs_node_t* vfs_mkdir(vfs_node_t *parent, const char* name) {
    if (!parent || !parent->is_dir || !name) {
        return NULL;
    }

    vfs_node_t* node = kmalloc(sizeof(vfs_node_t));

    if (!node) {
        return NULL;
    }
    
    memset(node, 0, sizeof(vfs_node_t));

    node->name = strdup(name);

    if (!node->name) {
        kfree(node);
        return NULL;
    }

    node->is_dir = true;
    node->parent = parent;
    node->fs = parent->fs;

    node->next = parent->children;
    parent->children = node;

    return node;
}

vfs_node_t* vfs_get_root(void) {
    return vfs_root;
}

void vfs_ls(vfs_node_t *dir, vfs_node_t *tty) {
    if (!dir || !dir->is_dir || !tty) {
        return;
    }

    vfs_load_children(dir);

    vfs_node_t *child = dir->children;

    while (child) {
        vfs_write(tty, child->name, strlen(child->name));

        if (child->is_dir) {
            vfs_write(tty, "/", 1);
        }

        vfs_write(tty, "\n", 1);

        child = child->next;
    }
}

static void vfs_umount_node(vfs_node_t *node) {
    if (!node) {
        return;
    }

    vfs_node_t *child = node->children;

    while (child) {
        vfs_node_t *next = child->next;

        vfs_umount_node(child);

        child = next;
    }

    if (node->fs && node->internal && node->fs->umount) {
        node->fs->umount(node->internal);
        node->internal = NULL;
    }

    node->fs = NULL;
}

void vfs_umount_all(void) {
    if (!vfs_root) {
        return;
    }

    vfs_umount_node(vfs_root);

    vfs_root = NULL;
}

static vfs_node_t* vfs_cwd = NULL;

void vfs_replace_root(vfs_node_t* new_root) {
    if (!new_root) {
        return;
    }

    vfs_node_t* old_root = vfs_root;

    if (old_root) {
        vfs_node_t* child = old_root->children;

        while (child) {
            vfs_node_t* next = child->next;

            child->parent = new_root;

            child->next = new_root->children;
            new_root->children = child;

            child = next;
        }

        old_root->children = NULL;
    }

    vfs_root = new_root;

    if (!vfs_cwd || vfs_cwd == old_root) {
        vfs_cwd = new_root;
    }
}

vfs_node_t* vfs_get_cwd(void) {
    if (!vfs_cwd) {
        vfs_cwd = vfs_root;
    }

    return vfs_cwd;
}

bool vfs_cd(const char* path) {
    if (!path || !path[0]) {
        return false;
    }

    vfs_node_t* current;

    if (path[0] == '/') {
        current = vfs_root;
    } else {
        current = vfs_get_cwd();
    }

    char* copy = strdup(path);
    if (!copy) {
        return false;
    }

    char* token = strtok(copy, "/");

    while (token) {
        if (strcmp(token, ".") == 0) {
        }
        else if (strcmp(token, "..") == 0) {
            if (current->parent) {
                current = current->parent;
            }
        }
        else {
            vfs_load_children(current);

            vfs_node_t* child = vfs_find_child(current, token);

            if (!child || !child->is_dir) {
                kfree(copy);
                return false;
            }

            current = child;
        }

        token = strtok(NULL, "/");
    }

    kfree(copy);

    vfs_cwd = current;
    return true;
}

vfs_node_t *vfs_resolve(const char *path) {
    if (!path || !path[0]) {
        return NULL;
    }

    vfs_node_t *current;

    if (path[0] == '/') {
        current = vfs_root;
    } else {
        current = vfs_get_cwd();
    }

    if (!current) {
        return NULL;
    }

    char *copy = strdup(path);

    if (!copy) {
        return NULL;
    }

    char *token = strtok(copy, "/");

    while (token) {
        if (strcmp(token, ".") == 0) {

        } else if (strcmp(token, "..") == 0) {
            if (current->parent) {
                current = current->parent;
            }
        } else {
            if (!current->is_dir) {
                kfree(copy);
                return NULL;
            }

            vfs_load_children(current);

            current = vfs_find_child(current, token);

            if (!current) {
                kfree(copy);
                return NULL;
            }
        }

        token = strtok(NULL, "/");
    }

    kfree(copy);

    return current;
}

vfs_node_t* vfs_mount(const char* path, const char* fsname) {
    filesystem_t* fs = NULL;

    for (int i = 0; i < fs_count; i++) {
        if (strcmp(filesystems[i]->name, fsname) == 0) {
            fs = filesystems[i];
            break;
        }
    }

    if (!fs)
        return NULL;

    if (strcmp(path, "/") == 0) {
        vfs_node_t *new_root = fs->mount();

        if (!new_root) {
            return NULL;
        }

        vfs_replace_root(new_root);

        return vfs_root;
    }

    vfs_node_t *node = vfs_find_path_no_load(path);

    if (!node) {
        return NULL;
    }
        
    vfs_node_t* mounted = fs->mount();

    if (!mounted) {
        return NULL;
    }

    node->internal = mounted;
    vfs_set_fs_recursive(node, fs);

    return node;
}

void vfs_init(void) {
    vfs_root = kmalloc(sizeof(vfs_node_t));

    if (!vfs_root) {
        return;
    }

    memset(vfs_root, 0, sizeof(vfs_node_t));

    vfs_root->name = strdup("/");

    if (!vfs_root->name) {
        return;
    }

    vfs_root->is_dir = true;
}