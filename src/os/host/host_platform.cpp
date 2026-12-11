// Linux stand-in for the QNX layer. Kept deliberately small: it exists so the
// pipeline, tests and UI can run before the QNX SDK is installed. Nothing here
// is used in the QNX build.
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "../platform.h"

namespace clearview::platform {

int64_t now_ns() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

bool set_realtime(int priority) {
    sched_param sp{};
    sp.sched_priority = priority;
    return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0;
}

static void vlog(const char* lvl, const char* who, const char* fmt, va_list ap) {
    char buf[512];
    vsnprintf(buf, sizeof buf, fmt, ap);
    fprintf(stderr, "[%s] %s: %s\n", lvl, who, buf);
}

void log_info(const char* who, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog("info", who, fmt, ap);
    va_end(ap);
}

void log_error(const char* who, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog("error", who, fmt, ap);
    va_end(ap);
}

static int trace_fd() {
    static int fd = [] {
        const char* p = getenv("CLEARVIEW_TRACE");
        return p ? ::open(p, O_WRONLY | O_CREAT | O_APPEND, 0644) : -1;
    }();
    return fd;
}

void trace(TracePoint p, uint32_t a, uint32_t b) {
    const int fd = trace_fd();
    if (fd < 0) return;
    char line[128];
    const int n = snprintf(line, sizeof line, "%lld,%d,%d,%u,%u\n", static_cast<long long>(now_ns()),
                           static_cast<int>(getpid()), static_cast<int>(p), a, b);
    (void)!::write(fd, line, static_cast<size_t>(n));  // O_APPEND: one write per line stays whole
}

void trace_latency(TracePoint p, uint64_t seq, int64_t latency_ns) {
    const int fd = trace_fd();
    if (fd < 0) return;
    char line[160];
    const int n = snprintf(line, sizeof line, "%lld,%d,%d,%llu,L%lld\n", static_cast<long long>(now_ns()),
                           static_cast<int>(getpid()), 100 + static_cast<int>(p),
                           static_cast<unsigned long long>(seq), static_cast<long long>(latency_ns));
    (void)!::write(fd, line, static_cast<size_t>(n));
}

namespace {

std::string run_dir() {
    const char* d = getenv("CLEARVIEW_RUN");
    std::string s = d ? d : ("/tmp/clearview-" + std::to_string(getuid()));
    mkdir(s.c_str(), 0700);
    return s;
}

sockaddr_un addr_of(const std::string& name) {
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    const std::string path = run_dir() + "/" + name;
    if (path.size() >= sizeof a.sun_path) {
        // Truncation would make different sockets collide: refuse loudly instead.
        log_error("host", "socket path too long (%zu): set CLEARVIEW_RUN to a short dir", path.size());
        std::abort();
    }
    std::memcpy(a.sun_path, path.c_str(), path.size() + 1);
    return a;
}

enum : uint16_t { kWireReading = 1, kWireReaderDown = 2 };
struct Wire {
    uint16_t type;
    uint16_t pad[3];
    Reading r;
};

timespec rel_ts(int64_t ns) {
    if (ns < 0) ns = 0;
    timespec t{};
    t.tv_sec = ns / 1000000000LL;
    t.tv_nsec = ns % 1000000000LL;
    return t;
}

class HostGateServer : public GateServer {
public:
    ~HostGateServer() override {
        for (int fd : clients_) close(fd);
        if (lfd_ >= 0) close(lfd_);
    }
    bool open(std::string* err) override {
        lfd_ = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
        sockaddr_un a = addr_of("gate.sock");
        unlink(a.sun_path);
        if (lfd_ < 0 || bind(lfd_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(lfd_, 8) != 0) {
            if (err) *err = std::string("gate socket: ") + strerror(errno);
            return false;
        }
        return true;
    }
    GateEvent receive(int64_t deadline_ns) override {
        for (;;) {
            std::vector<pollfd> fds;
            fds.push_back({lfd_, POLLIN, 0});
            for (int fd : clients_) fds.push_back({fd, POLLIN, 0});
            const timespec ts = rel_ts(deadline_ns - now_ns());
            const int n = ppoll(fds.data(), fds.size(), &ts, nullptr);
            if (n == 0) return {GateEvent::kTimeout, {}};
            if (n < 0) return {errno == EINTR ? GateEvent::kInterrupted : GateEvent::kError, {}};
            if (fds[0].revents & POLLIN) {
                const int c = accept4(lfd_, nullptr, nullptr, SOCK_CLOEXEC);
                if (c >= 0) clients_.push_back(c);
            }
            for (size_t i = 1; i < fds.size(); ++i) {
                if (!(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
                Wire w{};
                const ssize_t got = recv(fds[i].fd, &w, sizeof w, 0);
                if (got <= 0) {
                    drop(fds[i].fd);
                    continue;
                }
                const char ack = 1;
                (void)!::send(fds[i].fd, &ack, 1, MSG_NOSIGNAL);
                if (got == static_cast<ssize_t>(sizeof w) && w.type == kWireReading)
                    return {GateEvent::kReading, w.r};
                if (w.type == kWireReaderDown) return {GateEvent::kReaderDown, {}};
            }
        }
    }

private:
    void drop(int fd) {
        close(fd);
        for (size_t i = 0; i < clients_.size(); ++i)
            if (clients_[i] == fd) clients_.erase(clients_.begin() + static_cast<long>(i));
    }
    int lfd_ = -1;
    std::vector<int> clients_;
};

class HostGateClient : public GateClient {
public:
    ~HostGateClient() override {
        if (fd_ >= 0) close(fd_);
    }
    bool connect(std::string* err) override {
        if (fd_ >= 0) close(fd_);
        fd_ = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
        sockaddr_un a = addr_of("gate.sock");
        if (fd_ < 0 || ::connect(fd_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
            if (err) *err = std::string("connect gate: ") + strerror(errno);
            close(fd_);
            fd_ = -1;
            return false;
        }
        timeval tv{0, 200000};  // a hung gate must not hang the reader forever
        setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        return true;
    }
    bool send(const Reading& r) override { return send_wire(kWireReading, r); }
    bool send_reader_down() { return send_wire(kWireReaderDown, Reading{}); }

private:
    bool send_wire(uint16_t type, const Reading& r) {
        if (fd_ < 0 && !connect(nullptr)) return false;
        Wire w{};
        w.type = type;
        w.r = r;
        if (::send(fd_, &w, sizeof w, MSG_NOSIGNAL) != static_cast<ssize_t>(sizeof w)) {
            close(fd_);
            fd_ = -1;
            return false;
        }
        char ack = 0;
        return recv(fd_, &ack, 1, 0) == 1;
    }
    int fd_ = -1;
};

class HostFrameLink : public FrameLink {
public:
    explicit HostFrameLink(std::string name) : name_(std::move(name)) {}
    ~HostFrameLink() override {
        if (fd_ >= 0) close(fd_);
    }
    bool offer(FrameRing& ring, int w, int h, int slots, std::string* err) override {
        if (!ring.create(name_, w, h, slots)) {
            if (err) *err = "cannot create ring " + name_;
            return false;
        }
        fd_ = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        to_ = addr_of("reader.sock");
        return fd_ >= 0;
    }
    void ring(uint64_t seq) override {
        (void)!sendto(fd_, &seq, sizeof seq, MSG_DONTWAIT, reinterpret_cast<sockaddr*>(&to_), sizeof to_);
    }
    bool join(FrameRing& ring, bool bell, std::string* err) override {
        if (bell && fd_ < 0) {
            fd_ = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
            sockaddr_un a = addr_of("reader.sock");
            unlink(a.sun_path);
            if (fd_ < 0 || bind(fd_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
                if (err) *err = std::string("bell: ") + strerror(errno);
                return false;
            }
        }
        if (!ring.open_readonly(name_)) {
            if (err) *err = "ring " + name_ + " not there yet";
            return false;
        }
        return true;
    }
    bool rejoin(FrameRing& ring) override { return ring.replaced() && ring.open_readonly(name_); }
    bool wait(int64_t timeout_ns, uint64_t* seq) override {
        uint64_t v = 0;
        bool got = false;
        while (recv(fd_, &v, sizeof v, MSG_DONTWAIT) == static_cast<ssize_t>(sizeof v)) got = true;  // drain
        if (!got) {
            pollfd p{fd_, POLLIN, 0};
            const timespec ts = rel_ts(timeout_ns);
            if (ppoll(&p, 1, &ts, nullptr) <= 0) return false;
            while (recv(fd_, &v, sizeof v, MSG_DONTWAIT) == static_cast<ssize_t>(sizeof v)) got = true;
        }
        if (got && seq) *seq = v;
        return got;
    }

private:
    std::string name_;
    int fd_ = -1;
    sockaddr_un to_{};
};

struct BoardShm {
    std::atomic<uint64_t> version;
    GateState state;
};

class HostStateBoard : public StateBoard {
public:
    ~HostStateBoard() override {
        if (b_) munmap(b_, sizeof(BoardShm));
    }
    bool serve(std::string* err) override { return map(true, err); }
    bool attach(std::string* err) override { return map(false, err); }
    void publish(const GateState& s) override {
        b_->version.fetch_add(1, std::memory_order_acq_rel);
        std::atomic_thread_fence(std::memory_order_release);
        std::memcpy(&b_->state, &s, sizeof s);
        std::atomic_thread_fence(std::memory_order_release);
        b_->version.fetch_add(1, std::memory_order_acq_rel);
    }
    bool next(GateState& out, uint64_t after, int timeout_ms) override {
        const int64_t until = now_ns() + static_cast<int64_t>(timeout_ms) * 1000000;
        do {
            const uint64_t v = b_->version.load(std::memory_order_acquire);
            if (!(v & 1)) {
                GateState s;
                std::memcpy(&s, &b_->state, sizeof s);
                std::atomic_thread_fence(std::memory_order_acquire);
                if (b_->version.load(std::memory_order_acquire) == v && s.magic == kStateMagic && s.seq > after) {
                    out = s;
                    return true;
                }
            }
            timespec ts{0, 4000000};
            nanosleep(&ts, nullptr);
        } while (now_ns() < until);
        return false;
    }

private:
    bool map(bool create, std::string* err) {
        const char* name = "/clearview.state";
        int fd = create ? shm_open(name, O_RDWR | O_CREAT, 0644) : shm_open(name, O_RDONLY, 0);
        if (fd < 0) {
            if (err) *err = std::string("state shm: ") + strerror(errno);
            return false;
        }
        // A new gate wipes the previous run's state in place (same object, so a
        // client that is already attached sees it too), then publishes fresh.
        if (create && (ftruncate(fd, 0) != 0 || ftruncate(fd, sizeof(BoardShm)) != 0)) {
            close(fd);
            return false;
        }
        void* p = mmap(nullptr, sizeof(BoardShm), create ? PROT_READ | PROT_WRITE : PROT_READ, MAP_SHARED, fd, 0);
        close(fd);
        if (p == MAP_FAILED) return false;
        b_ = static_cast<BoardShm*>(p);
        return true;
    }
    BoardShm* b_ = nullptr;
};

class HostHeartbeat : public Heartbeat {
public:
    bool start(const char*, int64_t, std::string*) override { return true; }
    void beat() override {}
};

}  // namespace

std::unique_ptr<GateServer> GateServer::make() { return std::make_unique<HostGateServer>(); }
std::unique_ptr<GateClient> GateClient::make() { return std::make_unique<HostGateClient>(); }
std::unique_ptr<FrameLink> FrameLink::make(const std::string& ring_name) {
    return std::make_unique<HostFrameLink>(ring_name);
}
std::unique_ptr<StateBoard> StateBoard::make() { return std::make_unique<HostStateBoard>(); }
std::unique_ptr<Heartbeat> Heartbeat::make() { return std::make_unique<HostHeartbeat>(); }

// Host supervisor uses this to stand in for HAM's notify-pulse action.
bool host_notify_reader_down() {
    HostGateClient c;
    if (!c.connect(nullptr)) return false;
    return c.send_reader_down();
}

}  // namespace clearview::platform
