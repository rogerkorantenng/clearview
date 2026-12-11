/* cv-hamprobe: can the caller reach HAM and remove a watch? Run as uid 1000 after the lockdown.
 *   cv-hamprobe [entity]     (default cv-gate-hb)
 * Build: qcc -Vgcc_ntox86_64 -o cv-hamprobe tools/qemu/cv_hamprobe.c -lham */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <ha/ham.h>
int main(int argc, char **argv) {
    const char *e = argc > 1 ? argv[1] : "cv-gate-hb";
    printf("uid %d gid %d\n", (int)getuid(), (int)getgid());
    int c = ham_connect(0);
    printf("ham_connect: %s\n", c == -1 ? strerror(errno) : "ok");
    if (c == -1) return 1;
    int d = ham_detach_name(0, e, 0);
    printf("ham_detach_name(%s): %s\n", e, d == -1 ? strerror(errno) : "DONE");
    ham_disconnect(0);
    return d == -1 ? 1 : 0;
}
