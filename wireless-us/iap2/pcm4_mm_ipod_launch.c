/*
 * pcm4-mm-ipod (r5): what usblauncher starts as mm-ipod while wired
 * turn-by-turn is set up for this boot.
 *
 * pcm4ac-iap2-align.sh copies the stock /mnt/app/armle/usr/sbin/mm-ipod to RAM
 * (mm-ipod.stock, checked here against the known CN/US builds) and lays a
 * process-manager link (ln -sP) from that path to this program. At each phone
 * plug-in this program execs the RAM copy with the same arguments, adding
 * libpcm4-iap2-rgd.so to LD_PRELOAD only while rgd.on exists (the keeper keeps
 * it in step with the "Turn-by-turn in cluster" switch) and rgd.rejected does
 * not. If the copy is missing or not a known build, it removes its own link
 * and execs the stock path, so the phone still gets stock wired CarPlay.
 *
 * Tool modes for the script: --pcm4-check FILE (known mm-ipod build; prints
 * the profile), --pcm4-same A B (identical contents).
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
#define GATE         LAUNCH_DIR "/rgd.on"
#define REJECTED     LAUNCH_DIR "/rgd.rejected"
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

static int sha_file(const char *path, char out[65])
{
    rgd_sha256_t s;
    unsigned char b[4096];
    ssize_t r;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    rgd_sha256_init(&s);
    while ((r = read(fd, b, sizeof(b))) > 0) rgd_sha256_update(&s, b, (size_t)r);
    close(fd);
    if (r < 0) return -1;
    rgd_sha256_hex(&s, out);
    return 0;
}

static int same_file(const char *a, const char *b)
{
    char x[65], y[65];
    return sha_file(a, x) == 0 && sha_file(b, y) == 0 && strcmp(x, y) == 0;
}

static const rgd_profile_t *known_exe(const char *path)
{
    char sha[65];
    return sha_file(path, sha) == 0 ? rgd_profile_by_exe(sha) : NULL;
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
    const rgd_profile_t *p;
    int preload;

    if (argc == 3 && strcmp(argv[1], "--pcm4-check") == 0) {
        p = known_exe(argv[2]);
        if (!p) return 1;
        printf("%s\n", p->name);
        return 0;
    }
    if (argc == 4 && strcmp(argv[1], "--pcm4-same") == 0) return same_file(argv[2], argv[3]) ? 0 : 1;

    p = known_exe(STOCK);
    if (!p) stock_path(argv, "mm-ipod.stock missing or not a known build");
    preload = access(GATE, F_OK) == 0 && access(REJECTED, F_OK) != 0 && access(LIB, R_OK) == 0;
    if (preload) add_preload();
    note(preload ? "start: route guidance" : "start: stock", p->name);
    execv(STOCK, argv);
    stock_path(argv, strerror(errno));
    return 127;
}
