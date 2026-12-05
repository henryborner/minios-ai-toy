#ifndef MINIOS_VFS_H
#define MINIOS_VFS_H

/* =============================================================================
 *  MiniOS 2.0 - Unified Virtual File System (VFS) dispatch table
 *
 *  Maps drive prefixes ('C' = RAMFS/MiniFS, 'D'..'G' = FAT32 volumes 0..3)
 *  through a static mount table (vfs_mounts[VFS_MAX_MOUNTS]) and per-backend
 *  vfs_ops function pointers so syscalls never branch on drive letters.
 * ============================================================================= */

struct fd_entry;
struct user_stat;
struct user_dirent;

#define VFS_MAX_MOUNTS 5 /* 0 = C: (RAMFS/MiniFS), 1..4 = D:..G: (FAT32) */

struct vfs_ops {
    const char *name;
    int (*open_ro)(int vol_idx, const char *path, struct fd_entry *e);
    int (*open_ex)(int vol_idx, const char *path, unsigned int flags, struct fd_entry *e);
    int (*read)(struct fd_entry *e, unsigned char *buf, unsigned int len);
    int (*write)(struct fd_entry *e, const unsigned char *buf, unsigned int len);
    int (*seek)(struct fd_entry *e, int offset, int whence);
    int (*close)(struct fd_entry *e);
    int (*stat)(int vol_idx, const char *path, struct user_stat *out);
    int (*unlink)(int vol_idx, const char *path);
    int (*rename)(int vol_idx, const char *old_path, const char *new_path);
    int (*mkdir)(int vol_idx, const char *path);
    int (*rmdir)(int vol_idx, const char *path);
    int (*readdir)(int vol_idx, const char *path, unsigned int index, struct user_dirent *out);
};

struct vfs_mount {
    char drive;               /* 'C'..'G' */
    int vol_idx;              /* -1 for C:, 0..3 for D:..G: */
    const struct vfs_ops *ops;
};

static inline int vfs_resolve_mount_index(const char *path) {
    if (path && path[0] && path[1] == ':') {
        char c = path[0];
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        if (c >= 'D' && c <= 'G')
            return 1 + (int)(c - 'D');
        if (c == 'C')
            return 0;
        /* A real drive letter that is not mounted.  Returning 0 here used to
         * route A:, B: and H:..Z: into the RAMFS mount, so mkdir("H:/X")
         * reported EROFS instead of ENODEV and rename("H:/A","C:/B") looked
         * like a same-mount rename. */
        return -1;
    }
    /* No drive letter at all: RAMFS, as before. */
    return 0;
}

#endif /* MINIOS_VFS_H */
