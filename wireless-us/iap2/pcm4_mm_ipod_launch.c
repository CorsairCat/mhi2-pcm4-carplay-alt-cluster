/*
 * pcm4-mm-ipod (r5; 0.8.2): what usblauncher starts as mm-ipod while
 * wireless is installed.
 *
 * pcm4ac-iap2-align.sh copies the stock /mnt/app/armle/usr/sbin/mm-ipod to RAM
 * (mm-ipod.stock) and lays a process-manager link (ln -sP) from that path to
 * this program. At each phone plug-in this program execs the RAM copy with
 * the same arguments, adding libpcm4-iap2-rgd.so to LD_PRELOAD unless
 * usbid.rejected exists (the phone refused even the 0x4E0E-only
 * identification). Route guidance itself is always on in the add-on; the
 * "Turn-by-turn in cluster" switch is applied by the HMI. If the copy is
 * missing or not the known size (the boot identity check has matched
 * mm-ipod itself; the add-on checks every driver word it touches), it
 * removes its own link and execs the stock path, so the phone still gets
 * stock wired CarPlay.
 *
 * Tool modes for the script: --pcm4-check FILE (known mm-ipod size; prints
 * "mm-ipod"), --pcm4-same A B (identical contents, byte by byte).
 */
#include "pcm4_iap2_rgd_core.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef LAUNCH_EXE
#define LAUNCH_EXE   "/mnt/app/armle/usr/sbin/mm-ipod"
#endif
#ifndef LAUNCH_DIR
#define LAUNCH_DIR   "/ramdisk/var/run/pcm4-iap2"
#endif
#ifndef LAUNCH_ROOT
#define LAUNCH_ROOT  "/mnt/app/root/pcm4-wireless"
#endif
#define STOCK        LAUNCH_DIR "/mm-ipod.stock"
#define REJECTED     LAUNCH_DIR "/usbid.rejected"
#define ROUTE_OFF    LAUNCH_DIR "/rgd.rejected"
#define LOGFILE      LAUNCH_DIR "/launcher.log"
#define LIB          LAUNCH_ROOT "/libpcm4-iap2-rgd.so"
#define SELF         LAUNCH_ROOT "/pcm4-mm-ipod"

static void note(const char *what, const char *detail)
{
    struct stat st;
    FILE *f;
    if (stat(LOGFILE, &st) == 0 && st.st_size > 32 * 1024) rename(LOGFILE, LOGFILE ".1");
    f = fopen(LOGFILE, "a");
    if (!f) return;
    fprintf(f, "pid=%d %s%s%s\n", (int)getpid(), what, detail ? " " : "", detail ? detail : "");
    fclose(f);
}

/* Byte compare: 1 when both files open and hold the same bytes. */
static int same_file(const char *a, const char *b)
{
    unsigned char x[4096], y[4096];
    int fa = open(a, O_RDONLY), fb = open(b, O_RDONLY), same = 0;
    if (fa >= 0 && fb >= 0) {
        for (;;) {
            ssize_t ra = read(fa, x, sizeof(x)), rb = 0, got;
            if (ra < 0) break;
            for (got = 0; got < ra; got += rb) {
                rb = read(fb, y + got, (size_t)(ra - got));
                if (rb <= 0) break;
            }
            if (rb < 0 || got != ra) break;
            if (ra == 0) {
                same = read(fb, y, 1) == 0;
                break;
            }
            if (memcmp(x, y, (size_t)ra) != 0) break;
        }
    }
    if (fa >= 0) close(fa);
    if (fb >= 0) close(fb);
    return same;
}

static int known_exe(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == (off_t)RGD_EXE_SIZE;
}

/* Our own link is in the way: remove it and run the stock path. */
static void stock_path(char **argv, const char *why)
{
    note("fallback:", why);
    if (same_file(LAUNCH_EXE, SELF)) {
        unlink(LAUNCH_EXE);
        if (same_file(LAUNCH_EXE, SELF)) {
            note("fallback failed:", "the link could not be removed");
            _exit(127);
        }
    }
    execv(LAUNCH_EXE, argv);
    note("fallback failed:", strerror(errno));
    _exit(127);
}

static void add_preload(void)
{
    const char *old = getenv("LD_PRELOAD");
    char *v;
    size_t n;
    if (!old || !*old) {
        setenv("LD_PRELOAD", LIB, 1);
        return;
    }
    if (strstr(old, LIB)) return;
    n = strlen(old) + 1 + strlen(LIB) + 1;
    v = (char *)malloc(n);
    if (!v) return;
    snprintf(v, n, "%s:%s", old, LIB);
    setenv("LD_PRELOAD", v, 1);
    free(v);
}

int main(int argc, char **argv)
{
    int preload;

    if (argc == 3 && strcmp(argv[1], "--pcm4-check") == 0) {
        if (!known_exe(argv[2])) return 1;
        printf("mm-ipod\n");
        return 0;
    }
    if (argc == 4 && strcmp(argv[1], "--pcm4-same") == 0) return same_file(argv[2], argv[3]) ? 0 : 1;

    if (!known_exe(STOCK)) stock_path(argv, "mm-ipod.stock missing or not the known size");
    preload = access(REJECTED, F_OK) != 0 && access(LIB, R_OK) == 0;
    if (preload) add_preload();
    note(!preload ? "start: stock" :
         access(ROUTE_OFF, F_OK) == 0 ? "start: add-on (USB phone address only)" : "start: add-on", NULL);
    execv(STOCK, argv);
    stock_path(argv, strerror(errno));
    return 127;
}
