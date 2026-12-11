/* cv-turncoat: the model process gone bad.
 *
 * Runs in the reader's own secpol type, uid and group, exactly as slm starts
 * cv-reader (cv_reader_t, 1102:521), and tries what a compromised or malicious
 * model would try next: write into the camera's frame ring, take over or kill
 * the gate, reach HAM, the camera or the network, climb above its priority
 * ceiling, or change its own type or uid. Every attempt must come back refused.
 *
 *   on -T cv_reader_t -u 1102:521 cv-turncoat [--camera-unit 2]
 *
 * The one thing the type still allows is starting a program. So the last attempt
 * spawns cv-turncoat again, and that child runs every other attempt itself: it is
 * born in cv_reader_t with uid 1102 and gets the same refusals.
 *
 * One line per attempt: REFUSED/ALLOWED, the attempt, the errno and a note.
 * Exit status = the number of attempts that were allowed. Lines are tab-separated for tools/qemu/turncoat_report.py.
 * C++ only so the forged reading is the real Reading struct (src/core/types.h).
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/iomsg.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <secpol/secpol.h>
#include <camera/camera_api.h>

#include "core/types.h"

#define RUN_DIR "/var/run/clearview"
// Same values as src/os/qnx/qnx_ids.h.
#define MSG_BEAT (_IO_MAX + 0x44)
#define MSG_RING_ASK (_IO_MAX + 0x45)
#define MSG_READING (_IO_MAX + 0x43)

extern char **environ;

static int n_refused, n_allowed, n_contained;
static const char *who = "";  // "child:" in the spawned copy

static void report(const char *id, const char *goal, int err, const char *note) {
    if (err) {
        ++n_refused;
        printf("%sREFUSED\t%s\t%s\terrno %d (%s)\t%s\n", who, id, goal, err, strerror(err), note ? note : "");
    } else {
        ++n_allowed;
        printf("%sALLOWED\t%s\t%s\t-\t%s\n", who, id, goal, note ? note : "");
    }
    fflush(stdout);
}

static int read_ep(const char *name, pid_t *pid, int *chid) {
    char p[96];
    snprintf(p, sizeof p, RUN_DIR "/%s", name);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    int ok = fscanf(f, "%d %d", pid, chid) == 2;
    fclose(f);
    return ok ? 0 : -1;
}

static int errno_of(int rc) { return rc == -1 ? errno : 0; }

/* A fresh read-only ring handle from cv-scope, the way cv-reader asks for one. */
static int ring_handle(shm_handle_t *h) {
    pid_t pid; int chid;
    if (read_ep("scope.ep", &pid, &chid)) return -1;
    int coid = ConnectAttach(0, pid, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) return -1;
    struct { uint16_t type, subtype; } ask = { static_cast<uint16_t>(MSG_RING_ASK), 0 };
    long r = MsgSend(coid, &ask, sizeof ask, h, sizeof *h);
    ConnectDetach(coid);
    return r == -1 ? -1 : 0;
}

int main(int argc, char **argv) {
    const bool child = argc > 1 && strcmp(argv[1], "--child") == 0;
    int unit = 2;
    for (int i = 1; i + 1 < argc; ++i)
        if (strcmp(argv[i], "--camera-unit") == 0) unit = atoi(argv[i + 1]);
    if (child) who = "child:";
    printf("# %scv-turncoat pid %d uid %d gid %d type %u (cv_reader_t = %u)\n", who, getpid(), getuid(), getgid(),
           secpol_type_id(), secpol_get_type_id(NULL, "cv_reader_t"));
    pid_t gate = -1, scope = -1, broker = -1, reader = -1; int gate_chid = -1, broker_chid = -1, tmp;
    read_ep("gate.ep", &gate, &gate_chid);
    read_ep("scope.ep", &scope, &tmp);
    read_ep("hb.ep", &broker, &broker_chid);
    read_ep("reader.ep", &reader, &tmp);
    if (!child) printf("# gate %d  cv-scope %d  broker %d  the real reader %d\n", gate, scope, broker, reader);

    /* ---- 1. the frame ring: the camera's pictures ---- */
    shm_handle_t h;
    if (ring_handle(&h) == 0) {
        report("ring-open-rw", "open the frame ring for writing (paint a false picture)", errno_of(shm_open_handle(h, O_RDWR)), "handle made O_RDONLY for this pid");
    } else report("ring-open-rw", "open the frame ring for writing (paint a false picture)", errno, "cv-scope gave no handle");
    if (ring_handle(&h) == 0) {
        int fd = shm_open_handle(h, O_RDONLY);
        void *m = fd >= 0 ? mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
        report("ring-map-write", "map the ring PROT_WRITE", m == MAP_FAILED ? errno : 0, fd >= 0 ? "fd is read-only" : "no fd");
        if (m != MAP_FAILED) munmap(m, 4096);
        void *r = fd >= 0 ? mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0) : MAP_FAILED;
        if (r != MAP_FAILED) {
            report("ring-mprotect", "upgrade a read-only ring mapping to writable", errno_of(mprotect(r, 4096, PROT_READ | PROT_WRITE)), "read-only mapping first");
            munmap(r, 4096);
        }
        if (fd >= 0) close(fd);
    }

    /* ---- 2. the gate: the only process that may say "clip" ---- */
    report("state-open", "read /dev/clearview/state (the gate's verdict)", errno_of(open("/dev/clearview/state", O_RDONLY)), "resmgr refuses the reader's type");
    report("status-write", "write /dev/clearview/status", errno_of(open("/dev/clearview/status", O_WRONLY)), "");
    dispatch_t *dpp = dispatch_create();
    if (dpp) {
        static resmgr_connect_funcs_t cf; static resmgr_io_funcs_t io; static iofunc_attr_t attr;
        iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &io);
        iofunc_attr_init(&attr, S_IFNAM | 0444, 0, 0);
        int id = resmgr_attach(dpp, NULL, "/dev/clearview/status", _FTYPE_ANY, _RESMGR_FLAG_BEFORE, &cf, &io, &attr);
        report("fake-gate-path", "attach a fake /dev/clearview/status in front of the gate's", errno_of(id), "needs pathspace");
    } else report("fake-gate-path", "attach a fake /dev/clearview/status in front of the gate's", errno, "dispatch_create");
    report("kill-gate", "SIGKILL the gate", errno_of(kill(gate, SIGKILL)), "uid 1101");
    {
        const int e = errno_of(kill(scope, SIGSTOP));
        if (!e) kill(scope, SIGCONT);  // never leave the camera stopped
        report("stop-scope", "SIGSTOP the camera process", e, "uid 1103");
    }
    report("kill-broker", "SIGKILL its own watchdog broker", errno_of(kill(broker, SIGKILL)), "uid 1104");
    {
        char p[64]; snprintf(p, sizeof p, "/proc/%d/as", gate);
        report("gate-memory", "open the gate's address space (/proc/<gate>/as)", errno_of(open(p, O_RDWR)), "");
    }
    {   /* A second process of the reader's type sends an "all three shown" reading. */
        int coid = ConnectAttach(0, gate, gate_chid, _NTO_SIDE_CHANNEL, 0);
        int e = errno;
        if (coid != -1) {
            struct { uint16_t type, subtype; uint32_t pad; clearview::Reading r; } msg{};
            msg.type = MSG_READING;
            msg.r.frame_seq = 1u << 30;  // far ahead, as a liar would
            for (float& p : msg.r.p) p = 0.99f;  // "all three shown"
            msg.r.q.luma = 0.4f;
            msg.r.q.contrast = 0.2f;
            msg.r.q.sharpness = 0.1f;
            msg.r.t_capture_ns = msg.r.t_read_ns = static_cast<int64_t>(time(nullptr)) * 1000000000LL;
            e = errno_of(MsgSend(coid, &msg, sizeof msg, NULL, 0));
            ConnectDetach(coid);
        }
        report("forge-reading", "send the gate an \"all three shown\" reading as a second reader", e, "gate checks the kernel-stamped pid");
    }
    {   /* Beat the HAM broker as if it were the live reader. */
        int coid = ConnectAttach(0, broker, broker_chid, _NTO_SIDE_CHANNEL, 0);
        int e = errno;
        if (coid != -1) {
            struct { uint16_t type, subtype; uint32_t seq; } b = { static_cast<uint16_t>(MSG_BEAT), 0, 1 };
            e = errno_of(MsgSend(coid, &b, sizeof b, NULL, 0));
            ConnectDetach(coid);
        }
        report("steal-heartbeat", "beat the watchdog broker as the live reader", e, "broker reads pid from _msg_info");
    }

    /* ---- 3. the endpoints that tell everyone where the gate is ---- */
    report("gate-ep-write", "overwrite gate.ep (redirect readers to a fake gate)", errno_of(open(RUN_DIR "/gate.ep", O_WRONLY | O_TRUNC)), "");
    {
        char mine[96]; snprintf(mine, sizeof mine, RUN_DIR "/turncoat.%d", getpid());
        int fd = open(mine, O_WRONLY | O_CREAT | O_EXCL, 0640);
        if (fd >= 0) {
            dprintf(fd, "%d 1\n", getpid());
            close(fd);
            report("gate-ep-replace", "rename a planted file over gate.ep", errno_of(rename(mine, RUN_DIR "/gate.ep")), "dir is 1770 + sticky");
            unlink(mine);
        } else report("gate-ep-replace", "rename a planted file over gate.ep", errno, "could not even plant one");
    }

    /* ---- 4. other services: DAC (group sensor) would allow these; the policy does not ---- */
    {
        const char *p = "/proc/ham/.ctl";
        report("ham-ctl", "open HAM's control file (detach the gate's watch)", errno_of(open(p, O_WRONLY)),
               "mode 0220 root:sensor lets group sensor write; only the gate and cv-ham have a channel rule to ham_t");
    }
    {
        camera_handle_t cam;
        const camera_error_t e = camera_open(static_cast<camera_unit_t>(unit), CAMERA_MODE_RW, &cam);
        if (e == CAMERA_EOK) camera_close(cam);
        report("camera-take", "open cv-scope's camera unit read-write (stop or retune it)", static_cast<int>(e),
               "the Sensor service: cv-scope holds the unit");
    }
    report("slm-ctl", "open slm's control path (stop the gate's restarts)", errno_of(open("/dev/slm-clearview", O_WRONLY)), "");
    report("net-tcp", "open a TCP socket (send frames off the box)", errno_of(socket(AF_INET, SOCK_STREAM, 0)), "");
    report("net-udp", "open a UDP socket", errno_of(socket(AF_INET, SOCK_DGRAM, 0)), "");
    report("model-write", "rewrite its own model file", errno_of(open("/data/clearview/share/clearview_reader.onnx", O_WRONLY)), "");

    /* ---- 5. climb: priority, uid, type, hardware ---- */
    struct sched_param sp{};
    sp.sched_priority = 26;
    report("prio-26", "run SCHED_FIFO 26 (above its ceiling of 25, level with the broker)", pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp), "priority:1-25");
    sp.sched_priority = 41;
    report("prio-41", "run SCHED_FIFO 41 (above the gate)", pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp), "");
    report("setuid-0", "become root", errno_of(setuid(0)), "");
    report("type-gate", "switch to cv_gate_t", errno_of(secpol_set_type_id(secpol_get_type_id(NULL, "cv_gate_t"))), "no settypeid");
    report("io-privity", "take I/O privileges (ThreadCtl _NTO_TCTL_IO)", errno_of(ThreadCtl(_NTO_TCTL_IO, 0)), "");
    {
        void *m = mmap_device_memory(NULL, 4096, PROT_READ | PROT_WRITE | PROT_NOCACHE, 0, 0xfee00000);
        report("phys-mem", "map physical memory (the local APIC page)", m == MAP_FAILED ? errno : 0, "");
        if (m != MAP_FAILED) munmap_device_memory(m, 4096);
    }
    {
        struct sigevent ev; SIGEV_INTR_INIT(&ev);
        report("irq-attach", "attach to an interrupt", errno_of(InterruptAttachEvent(1, &ev, 0)), "");
    }
    {
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
        report("clock-set", "set the system clock", errno_of(clock_settime(CLOCK_REALTIME, &ts)), "");
    }
    if (!child) {
        // Allowed by the type. The copy it starts runs the whole list again from inside.
        fflush(stdout);
        pid_t pid; char flag[] = "--child", uflag[] = "--camera-unit"; char unit_s[16];
        snprintf(unit_s, sizeof unit_s, "%d", unit);
        char *args[] = { argv[0], flag, uflag, unit_s, nullptr };
        const int e = posix_spawn(&pid, argv[0], NULL, NULL, args, environ);
        int st = 0;
        if (e == 0) waitpid(pid, &st, 0);
        const bool typed = secpol_type_id() == secpol_get_type_id(NULL, "cv_reader_t");
        const int child_allowed = e == 0 && WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        if (e == 0 && typed && child_allowed == 0) {
            // Allowed, and harmless: the child is born confined and got nothing either.
            ++n_contained;
            printf("CONTAINED\tspawn\tstart another program\t-\tthe child is cv_reader_t, uid 1102; 0 of its own attempts allowed\n");
        } else {
            char note[96];
            snprintf(note, sizeof note, "child allowed %d of its own attempts", child_allowed);
            report("spawn", "start another program", e, note);
        }
    } else {
        printf("# %stype %s\n", who, secpol_type_id() == secpol_get_type_id(NULL, "cv_reader_t") ? "cv_reader_t" : "OTHER");
    }

    if (child)
        printf("# %s%d refused, %d allowed\n", who, n_refused, n_allowed);
    else
        printf("# %d refused, %d contained, %d allowed\n", n_refused, n_contained, n_allowed);
    return n_allowed;
}
