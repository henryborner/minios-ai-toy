#!/usr/bin/env python3
"""Single source of truth for MiniOS 2.0 1.44 MB floppy & kernel layout."""
from __future__ import annotations

SECTOR_SIZE = 512
FLOPPY_SECTORS = 2880
FLOPPY_SIZE = FLOPPY_SECTORS * SECTOR_SIZE      # 1,474,560 bytes

BOOT_SIZE = SECTOR_SIZE                         # LBA 0
KERNEL_LBA = 1
KERNEL_SECTORS = 512                            # LBA 1..512
KERNEL_MAX = KERNEL_SECTORS * SECTOR_SIZE       # 262,144 bytes
KERNEL_BSS_LIMIT = 0x400000                     # user space begins at 4 MiB

PACK_SECTORS = 64                               # LBA 513..576
PACK_BYTES = PACK_SECTORS * SECTOR_SIZE         # 32,768 bytes
PACK_OFFSET = (KERNEL_LBA + KERNEL_SECTORS) * SECTOR_SIZE

STAGE2_LBA = 577                                # LBA 577
STAGE2_OFFSET = STAGE2_LBA * SECTOR_SIZE
STAGE2_SIZE = SECTOR_SIZE

FS_LBA = 584                                    # MiniFS: LBA 584..2559
FS_OFFSET = FS_LBA * SECTOR_SIZE
SAVEFS_LBA = 2560                               # SaveFS MSV3: LBA 2560..2819
FS_MAX_BYTES = (SAVEFS_LBA - FS_LBA) * SECTOR_SIZE
