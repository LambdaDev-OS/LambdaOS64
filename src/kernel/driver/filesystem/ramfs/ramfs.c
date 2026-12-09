#include <stdint.h>
#include <ramfs.h>
#include <pmm.h>
#include <string.h>
#include <stddef.h>
#include <kprint.h>
#include <panic.h>
#include <heap.h>

ramfs_node_t* ramfs_root;

void ramfs_init(void) {
    ramfs_root = pmm_alloc(sizeof(ramfs_node_t));

    if (!ramfs_root) {
        log_error("Root allocation failed");
        return;
    }

    memset(ramfs_root, 0, sizeof(ramfs_node_t));

    ramfs_root->name = strdup("ramfs");

    if (!ramfs_root->name) {
        log_error("Strdup failed");
        return;
    }

    ramfs_root->is_dir = true;

    log_kernel("RAMFS: initialized!\n");
}

ramfs_node_t* ramfs_create(ramfs_node_t* dir, const char* name, bool is_dir) {
    if (!dir || !dir->is_dir || !name || !name[0]) {
        return NULL;
    }

    ramfs_node_t* n = pmm_alloc(sizeof(ramfs_node_t));

    if (!n) {
        return NULL;
    }

    memset(n, 0, sizeof(ramfs_node_t));

    n->name = strdup(name);

    if (!n->name) {
        pmm_free(n);
        return NULL;
    }

    n->is_dir = is_dir;
    n->parent = dir;

    n->next = dir->children;
    dir->children = n;

    return n;
}

size_t ramfs_write(ramfs_node_t* file, const void* buf, size_t len) {
    if (!file || file->is_dir || (!buf && len)) {
        return 0;
    }

    uint8_t* newbuf = NULL;

    if (len > 0) {
        newbuf = pmm_alloc(len);

        if (!newbuf) {
            return 0;
        }

        memcpy(newbuf, buf, len);
    }

    if (file->data) {
        pmm_free(file->data);
    }

    file->data = newbuf;
    file->size = len;

    return len;
}

size_t ramfs_read(ramfs_node_t* file, void* buf, size_t len) {
    if (file->is_dir) {
        return 0;
    }

    if (len > file->size) {
        len = file->size;
    }

    memcpy(buf, file->data, len);
    return len;
}

void ramfs_delete(ramfs_node_t* node) {
    ramfs_node_t** p = &node->parent->children;

    while (*p && *p != node) {
        p = &(*p)->next;
    }

    if (*p) {
        *p = node->next;
    }

    if (node->data) {
        pmm_free(node->data);
    }

    pmm_free(node->name);
    pmm_free(node);
}

static vfs_node_t *ramfs_wrap_node(ramfs_node_t *rnode, vfs_node_t *parent) {
    if (!rnode) {
        return NULL;
    }

    vfs_node_t *node = kmalloc(sizeof(vfs_node_t));

    if (!node) {
        return NULL;
    }
    
    memset(node, 0, sizeof(vfs_node_t));

    node->name = strdup(rnode->name);

    if (!node->name) {
        kfree(node);
        return NULL;
    }

    node->is_dir = rnode->is_dir;
    node->parent = parent;
    node->fs = &ramfs_fs;
    node->internal = rnode;
    node->size = rnode->size;

    if (parent) {
        node->next = parent->children;
        parent->children = node;
    }

    return node;
}

static void *ramfs_mount(void) {
    if (!ramfs_root) {
        ramfs_init();
    }

    if (!ramfs_root) {
        return NULL;
    }

    vfs_node_t *root = ramfs_wrap_node(ramfs_root, NULL);

    if (!root) {
        return NULL;
    }

    return root;
}

static vfs_node_t *ramfs_vfs_create_file(vfs_node_t *dir, const char *name) {
    if (!dir || !dir->is_dir || !dir->internal || !name || !name[0]) {
        return NULL;
    }

    ramfs_node_t *rdir = dir->internal;

    ramfs_node_t *rfile = ramfs_create(rdir, name, false);

    if (!rfile) {
        return NULL;
    }

    return ramfs_wrap_node(rfile, dir);
}

static vfs_node_t *ramfs_vfs_create_dir(vfs_node_t *dir, const char *name) {
    if (!dir || !dir->is_dir || !dir->internal || !name || !name[0]) {
        return NULL;
    }

    ramfs_node_t *rdir = dir->internal;

    ramfs_node_t *rchild = ramfs_create(rdir, name, true);

    if (!rchild) {
        return NULL;
    }

    return ramfs_wrap_node(rchild, dir);
}

static size_t ramfs_vfs_read(vfs_node_t *node, void *buf, size_t len) {
    if (!node || !node->internal || !buf || node->is_dir) {
        return 0;
    }

    ramfs_node_t *file = node->internal;

    if (node->read_offset >= file->size) {
        return 0;
    }

    size_t remaining = file->size - node->read_offset;

    if (len > remaining) {
        len = remaining;
    }

    memcpy(buf, file->data + node->read_offset, len);

    node->read_offset += len;

    return len;
}

static size_t ramfs_vfs_write(vfs_node_t *node, const void *buf, size_t len) {
    if (!node || !node->internal || node->is_dir || (!buf && len)) {
        return 0;
    }

    ramfs_node_t *file = node->internal;

    size_t written = ramfs_write(file, buf, len);

    node->size = file->size;
    node->read_offset = 0;

    return written;
}

static bool ramfs_vfs_delete(vfs_node_t *node) {
    if (!node || node->is_dir) {
        return false;
    }

    return true;
}

static void ramfs_load_children(vfs_node_t *node) {
    if (!node || !node->internal || !node->is_dir) return;

    ramfs_node_t *dir = node->internal;

    for (ramfs_node_t *child = dir->children; child; child = child->next) {
        bool found = false;

        for (vfs_node_t *vchild = node->children;
             vchild;
             vchild = vchild->next) {
            if (vchild->internal == child) {
                found = true;
                break;
            }
        }

        if (!found) {
            ramfs_wrap_node(child, node);
        }
    }
}

filesystem_t ramfs_fs = {
    .name = "ramfs",
    .mount = ramfs_mount,
    .umount = NULL,
    .load_children = ramfs_load_children,
    .create_file = ramfs_vfs_create_file,
    .create_dir = ramfs_vfs_create_dir,
    .read = ramfs_vfs_read,
    .write = ramfs_vfs_write,
    .delete = ramfs_vfs_delete
};