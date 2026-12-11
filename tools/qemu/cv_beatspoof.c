/* cv-beatspoof: the HAM-broker confused-deputy probe.
 * Sends cv-ham's beat broker beats that name another process (victim_pid) as "the reader".
 * Before the fix the broker took the pid from the pulse payload and armed
 * HAM to SIGKILL it; now the broker takes the sender's pid from the kernel (_msg_info)
 * and refuses senders that are not cv_reader_t.
 *   on -T cv_reader_t -u 1102:521 cv-beatspoof <victim_pid> [beats] [endpoint file]
 * The beat carries a claimed pid the broker must ignore.
 * Build: qcc -Vgcc_ntox86_64 -O2 -o cv-beatspoof tools/qemu/cv_beatspoof.c */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>

struct beat { uint16_t type; uint16_t subtype; int32_t claimed_pid; };

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: cv-beatspoof <victim_pid> [beats]\n"); return 2; }
    const int victim = atoi(argv[1]);
    const int n = argc > 2 ? atoi(argv[2]) : 3;
    printf("uid %d, my pid %d, claiming pid %d\n", (int)getuid(), (int)getpid(), victim);
    /* The broker's endpoint: /var/run/clearview/hb.ep ("pid chid"), group sensor. */
    FILE *f = fopen(argc > 3 ? argv[3] : "/var/run/clearview/hb.ep", "r");
    if (!f) { printf("hb.ep: %s\n", strerror(errno)); return 1; }
    int pid = 0, chid = 0;
    if (fscanf(f, "%d %d", &pid, &chid) != 2) { fclose(f); return 1; }
    fclose(f);
    int coid = ConnectAttach(0, pid, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) { printf("ConnectAttach broker: %s\n", strerror(errno)); return 1; }
    for (int i = 0; i < n; ++i) {
        struct beat b = { (uint16_t)(_IO_MAX + 0x44), 0, victim };
        int r = MsgSend(coid, &b, sizeof b, NULL, 0);
        printf("beat %d claiming pid %d: %s\n", i, victim, r == -1 ? strerror(errno) : "accepted");
        sleep(1);
    }
    ConnectDetach(coid);
    return 0;
}
