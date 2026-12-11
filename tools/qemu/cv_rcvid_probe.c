/* Does a reply to a timed-out rcvid ever land on a later message?
 *
 * The /dev/clearview channel has no _NTO_CHF_UNBLOCK, so a client whose read times
 * out is released by the kernel at once and the resmgr still holds its rcvid. This
 * probe repeats the worst case N times on one connection from one client thread:
 *   1. client MsgSend "old" with a 20 ms reply timeout; server receives it, never replies;
 *   2. client times out and at once sends "new" on the same coid;
 *   3. server receives "new", THEN replies "STALE" to the old rcvid, then "FRESH" to the new.
 * Counts: how often the old and new rcvids were equal, what MsgReply on the old one
 * returned, and whether the client's second send ever got "STALE".
 *   cv-rcvid-probe [rounds]
 */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <time.h>

static int chid;
static int rounds = 1000;
static volatile int same_rcvid, stale_ok, stale_esrch, stale_other, got_stale, got_fresh, send_err;

static void *server(void *arg) {
    (void)arg;
    char buf[16];
    for (int i = 0; i < rounds; ++i) {
        struct _msg_info info;
        rcvid_t old, cur;
        do old = MsgReceive(chid, buf, sizeof buf, &info); while (old == 0);
        do cur = MsgReceive(chid, buf, sizeof buf, &info); while (cur == 0);
        if (old == cur) ++same_rcvid;
        if (MsgReply(old, 0, "STALE", 6) == -1) {
            if (errno == ESRCH) ++stale_esrch; else ++stale_other;
        } else {
            ++stale_ok;
        }
        MsgReply(cur, 0, "FRESH", 6);
    }
    return NULL;
}

int main(int argc, char **argv) {
    if (argc > 1) rounds = atoi(argv[1]);
    chid = ChannelCreate(_NTO_CHF_DISCONNECT);  /* same flags as state_resmgr.cpp */
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (chid == -1 || coid == -1) { perror("channel"); return 1; }
    pthread_t t;
    pthread_create(&t, NULL, server, NULL);
    for (int i = 0; i < rounds; ++i) {
        char r[8] = {0};
        uint64_t ns = 20 * 1000000ULL;
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &ns, NULL);
        if (MsgSend(coid, "old", 4, r, sizeof r) != -1 || errno != ETIMEDOUT) ++send_err;
        memset(r, 0, sizeof r);
        if (MsgSend(coid, "new", 4, r, sizeof r) == -1) { ++send_err; continue; }
        if (strcmp(r, "STALE") == 0) ++got_stale;
        else if (strcmp(r, "FRESH") == 0) ++got_fresh;
    }
    pthread_join(t, NULL);
    printf("rounds %d\nold rcvid == new rcvid: %d\nreply to old rcvid: ok %d, ESRCH %d, other %d\n"
           "client's next send got STALE: %d, FRESH: %d, send errors %d\n",
           rounds, same_rcvid, stale_ok, stale_esrch, stale_other, got_stale, got_fresh, send_err);
    printf("RESULT: %s\n", got_stale == 0 && stale_ok == 0 ? "PASS (stale replies never delivered)"
                                                          : "FAIL (a stale reply reached a later message)");
    return 0;
}
