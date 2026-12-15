#ifndef FS_UTILS_H
#define FS_UTILS_H

#include <stddef.h>

#define FS_MAX_PATH 1024

void fs_init(const char *argv0);
void fs_resolve_path(char *buffer, size_t size, const char *filename);
void fs_prepare_parent_path(const char *filename);
/* Full path of a log file: <base>/logs/<name> (on the PSP, PSP/SAVEDATA/SM64PORT/logs, next to sm64config.txt, on the memory stick
 * or the PSP Go's internal storage the game runs from). The logs folder is made the first time. */
void fs_log_path(char *buffer, size_t size, const char *name);

#endif
