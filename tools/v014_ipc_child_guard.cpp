#include <cerrno>
#include <chrono>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif

namespace {

volatile sig_atomic_t process_group = -1;
volatile sig_atomic_t termination_requested = 0;

extern "C" void termination_requested_handler(int) {
  termination_requested = 1;
}

#ifdef __linux__
bool parent_process_exited(pid_t expected_parent) {
  // Parent PID changes when the process exits and this guard is reparented.
  // Unlike PR_SET_PDEATHSIG, this remains valid if launch()'s worker thread
  // exits while the owner process and child are still alive.
  return getppid() != expected_parent;
}
#endif

void close_inherited_descriptors() {
#if defined(__linux__) && defined(SYS_close_range)
  if (syscall(SYS_close_range, 3U, UINT_MAX, 0U) == 0) return;
#endif
  const long maximum = sysconf(_SC_OPEN_MAX);
  const int limit = maximum < 0 || maximum > 1'048'576
                        ? 65'536
                        : static_cast<int>(maximum);
  for (int fd = 3; fd < limit; ++fd) (void)close(fd);
}

void reap_adopted_children(pid_t group, pid_t expected_parent) {
  struct sigaction ignore_term {};
  ignore_term.sa_handler = termination_requested_handler;
  sigemptyset(&ignore_term.sa_mask);
  ignore_term.sa_flags = 0;
  (void)sigaction(SIGTERM, &ignore_term, nullptr);
  (void)kill(-group, SIGTERM);

  const auto graceful_deadline = std::chrono::steady_clock::now() +
                                 std::chrono::milliseconds(250);
  while (std::chrono::steady_clock::now() < graceful_deadline) {
#ifdef __linux__
    if (parent_process_exited(expected_parent)) {
      (void)kill(-group, SIGKILL);
      return;
    }
#endif
    int status = 0;
    const auto result = waitpid(-1, &status, WNOHANG);
    if (result > 0) continue;
    if (result < 0 && errno == ECHILD) return;
    usleep(5'000);
  }

  // The guard is the process-group leader, so this also kills the guard.
  // Its parent owns the leader PID until waitpid reaps it.
  (void)kill(-group, SIGKILL);
}

int run_engine(int argc, char** argv) {
  if (argc < 4 || std::strcmp(argv[1], "--pepepow-ipc-child-guard") != 0) {
    return 127;
  }

  char* parent_end = nullptr;
  errno = 0;
  const long parsed_parent = std::strtol(argv[2], &parent_end, 10);
  if (errno != 0 || parent_end == argv[2] || *parent_end != '\0' ||
      parsed_parent <= 0 ||
      parsed_parent > static_cast<long>(std::numeric_limits<pid_t>::max())) {
    return 127;
  }
  const auto expected_parent = static_cast<pid_t>(parsed_parent);
  if (getppid() != expected_parent) return 127;
  if (setpgid(0, 0) != 0 && getpgrp() != getpid()) return 127;
  process_group = static_cast<sig_atomic_t>(getpgrp());

#ifdef __linux__
  if (prctl(PR_SET_CHILD_SUBREAPER, 1) != 0) return 127;
#endif

  struct sigaction term_action {};
  term_action.sa_handler = termination_requested_handler;
  sigemptyset(&term_action.sa_mask);
  term_action.sa_flags = 0;
  if (sigaction(SIGTERM, &term_action, nullptr) != 0) return 127;
  sigset_t unblock;
  sigemptyset(&unblock);
  sigaddset(&unblock, SIGTERM);
  if (sigprocmask(SIG_UNBLOCK, &unblock, nullptr) != 0) return 127;

  close_inherited_descriptors();

  std::vector<char*> engine_argv;
  engine_argv.reserve(static_cast<std::size_t>(argc - 3) + 1);
  for (int index = 3; index < argc; ++index) engine_argv.push_back(argv[index]);
  engine_argv.push_back(nullptr);

  const pid_t engine = fork();
  if (engine < 0) return 127;
  if (engine == 0) {
    execv(engine_argv.front(), engine_argv.data());
    _exit(127);
  }

  (void)close(STDIN_FILENO);
  (void)close(STDOUT_FILENO);
  (void)close(STDERR_FILENO);

  int status = 0;
  for (;;) {
    const auto result = waitpid(engine, &status, WNOHANG);
    if (result == engine) break;
    if (result < 0 && errno == EINTR) continue;
    if (result < 0 && errno == ECHILD) break;
    if (result < 0) {
      (void)kill(-static_cast<pid_t>(process_group), SIGKILL);
      return 127;
    }
#ifdef __linux__
    if (parent_process_exited(expected_parent)) {
      (void)kill(-static_cast<pid_t>(process_group), SIGKILL);
      return 137;
    }
#endif
    usleep(10'000);
  }
  reap_adopted_children(static_cast<pid_t>(process_group), expected_parent);
  if (WIFEXITED(status)) return WEXITSTATUS(status);
  if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
  return 127;
}

}  // namespace

int main(int argc, char** argv) { return run_engine(argc, argv); }
