#include "base/process/command.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <memory>
#include <stdexcept>
#include <sys/wait.h>
#include <system_error>
#include <unistd.h>
#include <utility>

namespace lightroot {
namespace {
[[noreturn]] void fail(const std::string& what) {
    throw std::system_error(errno, std::generic_category(), what);
}

// An owned file descriptor that closes itself. Non-copyable so both ends of
// a pipe stay single-owner: whichever path leaves the scope, including a
// throw, closes exactly once and cannot double-close through a copy.
class Fd {
public:
    explicit Fd(int fd = -1) noexcept : fd_(fd) {}
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;

    ~Fd() {
        if (fd_ >= 0) {
            close(fd_);
        }
    }

    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    int fd_;
};

int waitFor(pid_t pid) {
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            fail("waitpid");
        }
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

void check(int code, const std::string& program) {
    if (code != 0) {
        throw std::runtime_error(program + " exited with status " + std::to_string(code));
    }
}
} // namespace

Command::Command(Args args, Env extra, Execution execution)
    : args_(std::move(args)), extra_(std::move(extra)), execution_(std::move(execution)) {
    if (args_.empty()) {
        throw std::invalid_argument("Missing program name");
    }
}

pid_t Command::start(int input, int output) const {
    std::vector<char*> argv;
    for (const auto& arg : args_) {
        argv.push_back(const_cast<char*>(arg.c_str()));
    }
    argv.push_back(nullptr);
    const auto pid = fork();
    if (pid < 0) {
        fail("fork");
    }
    if (pid == 0) {
        if (!execution_.directory.empty() && chdir(execution_.directory.c_str()) < 0) {
            perror("chdir");
            _exit(126);
        }
        if (execution_.clean) {
            if (clearenv() != 0) {
                _exit(126);
            }
            if (input < 0) {
                input = open("/dev/null", O_RDONLY);
                if (input < 0) {
                    _exit(126);
                }
            }
        }
        if (input >= 0 && dup2(input, STDIN_FILENO) < 0) {
            _exit(126);
        }
        if (execution_.clean && input > STDERR_FILENO) {
            close(input);
        }
        if (output >= 0 && dup2(output, STDOUT_FILENO) < 0) {
            _exit(126);
        }
        for (const auto& [name, value] : extra_) {
            if (setenv(name.c_str(), value.c_str(), 1) < 0) {
                _exit(126);
            }
        }
        execvp(argv[0], argv.data());
        perror(argv[0]);
        _exit(127);
    }
    return pid;
}

void Command::run() const {
    check(waitFor(start(-1, -1)), args_.front());
}

std::string Command::capture() const {
    const std::unique_ptr<FILE, int (*)(FILE*)> out(tmpfile(), fclose);
    if (!out) {
        fail("tmpfile");
    }
    const int fd = fileno(out.get());
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
        fail("fcntl");
    }
    check(waitFor(start(-1, fd)), args_.front());
    if (fseek(out.get(), 0, SEEK_SET) != 0) {
        fail("fseek");
    }
    std::string data;
    char chunk[8192];
    while (const auto n = fread(chunk, 1, sizeof(chunk), out.get())) {
        data.append(chunk, n);
        if (n < sizeof(chunk)) {
            break;
        }
    }
    if (ferror(out.get()) != 0) {
        fail("read process output");
    }
    return data;
}

void Command::pipeTo(const Command& consumer) const {
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) < 0) {
        fail("pipe2");
    }
    pid_t left = -1;
    pid_t right = -1;
    try {
        {
            // The ends live only for the launches: once both children hold
            // their duplicates, our copies must close or a consumer waiting
            // for EOF would never see it. The inner scope closes both, on
            // the success path and through a throw alike.
            const Fd read_end(ends[0]);
            const Fd write_end(ends[1]);
            left = start(-1, write_end.get());
            right = consumer.start(read_end.get(), -1);
        }
    } catch (...) {
        // Both pipe ends are already closed here; a child already started is
        // reaped so an exception path cannot leave a zombie behind.
        if (left > 0) {
            waitFor(left);
        }
        throw;
    }
    const int producer_status = waitFor(left);
    const int consumer_status = waitFor(right);
    check(consumer_status, consumer.args_.front());
    check(producer_status, args_.front());
}
} // namespace lightroot
