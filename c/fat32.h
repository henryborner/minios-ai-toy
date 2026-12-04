#ifndef MINIOS_FAT32_H
#define MINIOS_FAT32_H

#define FAT32_O_CREAT  1u
#define FAT32_O_TRUNC  2u
#define FAT32_O_WRITE  4u
#define FAT32_O_APPEND 8u

#define FAT32_NAME_MAX 255u

#define FAT32_KIND_FILE 3u
#define FAT32_KIND_DIR  4u

#define FAT32_MAX_VOLS  4

struct fat32_file {
    unsigned int first_clus;
    unsigned int cur_clus;
    unsigned int cur_clus_idx;
    unsigned int size;
    unsigned int offset;
    unsigned int dir_lba;
    unsigned short dir_off;
    unsigned char writable;
    unsigned char append;
    unsigned char dirty;
    unsigned char vol;
};

struct fat32_statfs {
    unsigned int total_kb;
    unsigned int free_kb;
    unsigned int cluster_bytes;
    char label[16];
};

int fat32_mount(void);
int fat32_mount_at(int vol_idx, int blk_idx);
int fat32_mounted(void);
int fat32_vol_mounted(int vol_idx);
int fat32_vol_blk_index(int vol_idx);
int fat32_last_errno(void);
int fat32_flush(void);
int fat32_statfs(struct fat32_statfs *out);
int fat32_statfs_vol(int vol_idx, struct fat32_statfs *out);
int fat32_stat(const char *path, unsigned int *out_size, unsigned int *out_kind);
int fat32_open(const char *path, unsigned int flags, struct fat32_file *out);
int fat32_read(struct fat32_file *f, unsigned char *buf, unsigned int len);
int fat32_write(struct fat32_file *f, const unsigned char *buf, unsigned int len);
int fat32_seek(struct fat32_file *f, int offset, int whence);
int fat32_close(struct fat32_file *f);
int fat32_unlink(const char *path);
int fat32_mkdir(const char *path);
int fat32_rmdir(const char *path);
int fat32_rename(const char *old_path, const char *new_path);
int fat32_readdir(const char *dir_path, unsigned int index,
                  char *out_name, unsigned int out_cap,
                  unsigned int *out_size, unsigned int *out_kind);
int fat32_load_file_to(const char *path, unsigned char *dst,
                       unsigned int max, unsigned int *out_size);

#endif
