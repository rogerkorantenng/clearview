/* Probe what a process may do in its secpol type: run with `on -T <type> -u <uid>:<gid> cv-probe`.
 * Tries socket(AF_INET), resmgr_attach() of a path, ChannelCreate(), and open+read /dev/clearview/status.
 * Prints one line per attempt with the errno. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/neutrino.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>

static void rep(const char *what, int ok, int err) {
    printf("%-34s %s%s%s\n", what, ok ? "ALLOWED" : "refused: ", ok ? "" : strerror(err), "");
}

int main(void) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    rep("socket(AF_INET, SOCK_STREAM)", s >= 0, errno);
    if (s >= 0) close(s);
    s = socket(AF_INET, SOCK_DGRAM, 0);
    rep("socket(AF_INET, SOCK_DGRAM)", s >= 0, errno);
    if (s >= 0) close(s);

    dispatch_t *dpp = dispatch_create();
    rep("dispatch_create()", dpp != NULL, errno);
    if (dpp) {
        static resmgr_connect_funcs_t cf; static resmgr_io_funcs_t io; static iofunc_attr_t attr;
        iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &io);
        iofunc_attr_init(&attr, S_IFNAM | 0666, 0, 0);
        int id = resmgr_attach(dpp, NULL, "/dev/clearview/probe", _FTYPE_ANY, 0, &cf, &io, &attr);
        rep("resmgr_attach(/dev/clearview/probe)", id != -1, errno);
        id = resmgr_attach(dpp, NULL, "/tmp/cv-probe", _FTYPE_ANY, 0, &cf, &io, &attr);
        rep("resmgr_attach(/tmp/cv-probe)", id != -1, errno);
    }
    int ch = ChannelCreate(_NTO_CHF_PRIVATE);
    rep("ChannelCreate(private)", ch != -1, errno);

    int fd = open("/dev/clearview/status", O_RDONLY);
    if (fd < 0) { rep("open(/dev/clearview/status)", 0, errno); }
    else {
        char b[256]; ssize_t n = read(fd, b, sizeof b - 1);
        rep("read(/dev/clearview/status)", n > 0, errno);
        close(fd);
    }
    return 0;
}
