#ifndef SM64_LAUNCH_PATH_H
#define SM64_LAUNCH_PATH_H

#include <pspiofilemgr.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Resolve relative/device-less launch arguments and recover a stale ms0:/ef0:
 * prefix only when the EBOOT actually exists on the other device. Keep the
 * resolved argument when starting the game so its saves use the same device. */
static int sm64_resolve_eboot_path(char *path, size_t size, const char *argv0) {
    char cwd[300];
    char *colon;
    SceIoStat st;
    size_t i;
    int n;

    if (size == 0) {
        return -1;
    }
    cwd[0] = '\0';
    if (getcwd(cwd, sizeof(cwd)) == NULL) {
        cwd[0] = '\0';
    }
    if (argv0 == NULL || argv0[0] == '\0') {
        argv0 = "EBOOT.PBP";
    }
    if (strchr(argv0, ':') != NULL) {
        n = snprintf(path, size, "%s", argv0);
    } else if (argv0[0] == '/' || argv0[0] == '\\') {
        colon = strchr(cwd, ':');
        n = snprintf(path, size, "%.*s%s", colon ? (int) (colon - cwd + 1) : 4,
                     colon ? cwd : "ms0:", argv0);
    } else {
        if (cwd[0] == '\0') {
            path[0] = '\0';
            return -1;
        }
        n = snprintf(path, size, "%s/%s", cwd, argv0);
    }
    if (n < 0 || (size_t) n >= size) {
        path[0] = '\0';
        return -1;
    }
    for (i = 0; path[i] != '\0'; i++) {
        if (path[i] == '\\') {
            path[i] = '/';
        }
    }

    if (sceIoGetstat(path, &st) < 0) {
        const char *other = NULL;
        const char *original = NULL;
        if (strncmp(path, "ms0:/", 5) == 0) {
            original = "ms0:";
            other = "ef0:";
        } else if (strncmp(path, "ef0:/", 5) == 0) {
            original = "ef0:";
            other = "ms0:";
        }
        if (other != NULL) {
            memcpy(path, other, 4);
            if (sceIoGetstat(path, &st) < 0) {
                memcpy(path, original, 4);
            }
        }
    }
    return 0;
}

#endif
