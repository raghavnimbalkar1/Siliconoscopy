// Preflight for the boot policy. The kernel block guard is already active.
// A forensic read-only open does not check Windows sleep state automatically.
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <ntfs-3g/volume.h>
#include <ntfs-3g/logfile.h>

static int clean_log(ntfs_volume *volume) {
    ntfs_inode *file = ntfs_inode_open(volume, FILE_LogFile);
    if (!file) return 0;
    ntfs_attr *data = ntfs_attr_open(file, AT_DATA, AT_UNNAMED, 0);
    RESTART_PAGE_HEADER *page = NULL;
    // Accept an empty log or a clean 1.x restart page. A 2.0 page can
    // indicate cached Windows metadata, even on a secondary partition.
    int clean = data && ntfs_check_logfile(data, &page) &&
                (!page || le16_to_cpu(page->major_ver) == 1) &&
                ntfs_is_logfile_clean(data, page);
    free(page);
    if (data) ntfs_attr_close(data);
    return ntfs_inode_close(file) == 0 && clean;
}

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    ntfs_volume *volume = ntfs_mount(argv[1], NTFS_MNT_RDONLY | NTFS_MNT_FORENSIC);
    if (!volume) return 1;
    int result = 0;
    if (!NVolReadOnly(volume)) result = 1;
    else if (volume->flags & VOLUME_IS_DIRTY) result = 2;
    else if (ntfs_volume_check_hiberfile(volume, 0)) result = 3;
    else if (!clean_log(volume)) result = 4;
    return ntfs_umount(volume, FALSE) ? 1 : result;
}
