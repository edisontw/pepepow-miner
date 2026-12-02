#include "pepepow/cuda_engine_ipc_process.hpp"

#include "pepepow/cuda_engine_ipc_frame.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <exception>
#include <future>
#include <limits>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace pepepow::cuda_engine_ipc {
namespace {

constexpr std::size_t kPipeChunkBytes = 4096;
constexpr std::size_t kMaxOutputQueueFrames = 256;
constexpr std::size_t kMaxOutputQueueBytes = 4 * 1024 * 1024;

#ifdef _WIN32
using NativeHandle = HANDLE;
constexpr NativeHandle kInvalidHandle = nullptr;

void close_handle(NativeHandle& handle) noexcept {
  if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
  handle = kInvalidHandle;
}

std::wstring utf8_to_wide(const std::string& value) {
  if (value.empty()) return {};
  const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                       value.data(), static_cast<int>(value.size()),
                                       nullptr, 0);
  if (count <= 0) throw ProcessError("process argument is not valid UTF-8");
  std::wstring result(static_cast<std::size_t>(count), L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                          static_cast<int>(value.size()), result.data(), count) != count) {
    throw ProcessError("could not convert process argument from UTF-8");
  }
  return result;
}

std::wstring quote_windows_argument(const std::wstring& value) {
  std::wstring result(1, L'"');
  std::size_t slashes = 0;
  for (const wchar_t c : value) {
    if (c == L'\\') {
      ++slashes;
      continue;
    }
    if (c == L'"') {
      result.append(slashes * 2 + 1, L'\\');
      result.push_back(L'"');
      slashes = 0;
      continue;
    }
    result.append(slashes, L'\\');
    slashes = 0;
    result.push_back(c);
  }
  result.append(slashes * 2, L'\\');
  result.push_back(L'"');
  return result;
}

std::wstring make_command_line(const ChildProcessConfig& config) {
  std::wstring result = quote_windows_argument(config.executable.wstring());
  for (const auto& argument : config.arguments) {
    result.push_back(L' ');
    result += quote_windows_argument(utf8_to_wide(argument));
  }
  return result;
}

std::vector<std::byte> make_attribute_storage(DWORD attribute_count,
                                               LPPROC_THREAD_ATTRIBUTE_LIST& list) {
  SIZE_T bytes = 0;
  SetLastError(ERROR_SUCCESS);
  const auto queried = InitializeProcThreadAttributeList(nullptr, attribute_count,
                                                          0, &bytes);
  if (queried || GetLastError() != ERROR_INSUFFICIENT_BUFFER || bytes == 0) {
    throw ProcessError("could not query process attribute-list size");
  }
  std::vector<std::byte> storage(bytes);
  list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  if (!InitializeProcThreadAttributeList(list, attribute_count, 0, &bytes)) {
    list = nullptr;
    throw ProcessError("could not initialize process attribute list");
  }
  return storage;
}

bool make_pipe(NativeHandle& read_end, NativeHandle& write_end) {
  SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  return CreatePipe(&read_end, &write_end, &security, 0) != FALSE;
}

void make_non_inheritable(NativeHandle handle) {
  if (!SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 0)) {
    throw ProcessError("could not clear pipe handle inheritance");
  }
}

#else
using NativeHandle = int;
constexpr NativeHandle kInvalidHandle = -1;

void close_handle(NativeHandle& handle) noexcept {
  if (handle >= 0) {
    while (close(handle) != 0 && errno == EINTR) {}
  }
  handle = kInvalidHandle;
}

void set_cloexec(NativeHandle fd) {
  const int flags = fcntl(fd, F_GETFD);
  if (flags < 0 || fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) {
    throw ProcessError("could not set close-on-exec on process pipe");
  }
}

void make_pipe(NativeHandle (&ends)[2]) {
  if (pipe(ends) != 0) throw ProcessError("could not create child process pipe");
  try {
    for (auto& end : ends) {
      if (end <= STDERR_FILENO) {
        const int normalized = fcntl(end, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
        if (normalized < 0) {
          throw ProcessError("could not move child pipe above standard descriptors");
        }
        close_handle(end);
        end = normalized;
      } else {
        set_cloexec(end);
      }
    }
  } catch (...) {
    close_handle(ends[0]);
    close_handle(ends[1]);
    throw;
  }
}

void block_sigpipe(sigset_t& previous, bool& already_pending) {
  sigset_t set;
  sigemptyset(&set);
  sigaddset(&set, SIGPIPE);
  if (pthread_sigmask(SIG_BLOCK, &set, &previous) != 0) {
    throw ProcessError("could not block SIGPIPE for child pipe writer");
  }
  sigset_t pending;
  if (sigpending(&pending) != 0) {
    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    throw ProcessError("could not inspect pending SIGPIPE state");
  }
  already_pending = sigismember(&pending, SIGPIPE) == 1;
}

void unblock_sigpipe(sigset_t& previous, bool already_pending) noexcept {
  if (!already_pending) {
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGPIPE);
    timespec immediate{};
    while (sigtimedwait(&set, nullptr, &immediate) < 0 && errno == EINTR) {}
  }
  pthread_sigmask(SIG_SETMASK, &previous, nullptr);
}
#endif

}  // namespace

class IpcChildProcess::Impl final {
 public:
  explicit Impl(ChildProcessConfig config)
      : config_(std::move(config)), stderr_(config_.stderr_capacity_bytes) {
    if (config_.executable.empty()) throw ProcessError("child executable path is empty");
    if (config_.max_queued_output_frames == 0 ||
        config_.max_queued_output_frames > kMaxOutputQueueFrames) {
      throw ProcessError("child output queue bound is outside 1..256 frames");
    }
    if (config_.max_pipe_write_chunk_bytes == 0 ||
        config_.max_pipe_write_chunk_bytes > kMaxFrameBytes) {
      throw ProcessError("child pipe write chunk bound is outside 1..1048576 bytes");
    }
  }

  ~Impl() { cleanup_noexcept(); }

  void start() {
    spawn_child();
    try {
      stdout_thread_ = std::thread([this] { stdout_loop(); });
      stderr_thread_ = std::thread([this] { stderr_loop(); });
      writer_thread_ = std::thread([this] { writer_loop(); });
    } catch (...) {
      terminate_native_tree(std::chrono::milliseconds(100));
      join_threads_noexcept();
      close_native_handles();
      throw;
    }
  }

  void send_frame(std::string body, Deadline deadline) {
    if (body.empty() || body.size() > kMaxFrameBytes) {
      throw ProcessError("outbound child frame is outside its permitted bound");
    }
    std::unique_lock<std::timed_mutex> send_lock(send_mutex_, std::defer_lock);
    if (!send_lock.try_lock_until(deadline)) {
      throw ProcessTimeout("timed out waiting to serialize child pipe write");
    }

    auto task = std::make_shared<WriteTask>(std::move(body));
    {
      std::lock_guard lock(writer_mutex_);
      if (writer_stopping_ || input_closed_) {
        throw ProcessError("child stdin is closed");
      }
      if (!writer_queue_.empty()) {
        throw ProcessError("bounded child stdin queue is full");
      }
      writer_queue_.push_back(task);
    }
    writer_condition_.notify_one();

    if (task->completion.wait_until(deadline) != std::future_status::ready) {
      try {
        terminate_tree(std::chrono::milliseconds(100));
      } catch (...) {
      }
      throw ProcessTimeout("timed out writing child IPC frame");
    }
    task->completion.get();
  }

  std::string receive_frame(Deadline deadline) {
    std::unique_lock lock(event_mutex_);
    if (!event_condition_.wait_until(lock, deadline, [this] {
          return !events_.empty() || reader_failed_ || tree_cleared_;
        })) {
      throw ProcessTimeout("timed out waiting for child IPC frame");
    }
    if (events_.empty()) throw ProcessError("child process ended before IPC response");
    auto event = std::move(events_.front());
    events_.pop_front();
    if (event.kind == EventKind::Frame) queued_output_bytes_ -= event.frame.size();
    lock.unlock();
    if (event.kind == EventKind::Frame) return std::move(event.frame);
    if (event.kind == EventKind::Eof) {
      throw ProcessError("child stdout reached EOF before a response");
    }
    throw ProcessError(event.error);
  }

  bool wait_for_exit(Deadline deadline, int& exit_code) {
    for (;;) {
      if (poll_exit(exit_code)) return true;
      if (Clock::now() >= deadline) return false;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  }

  void close_input(Deadline deadline) {
    std::unique_lock<std::timed_mutex> send_lock(send_mutex_, std::defer_lock);
    if (!send_lock.try_lock_until(deadline)) {
      throw ProcessTimeout("timed out waiting to close child stdin");
    }
    stop_writer_and_close_input();
  }

  void stop_writer_and_close_input() {
    {
      std::lock_guard lock(writer_mutex_);
      if (input_closed_) return;
      writer_stopping_ = true;
    }
    writer_condition_.notify_all();
    if (writer_thread_.joinable()) writer_thread_.join();
    close_handle(stdin_write_);
    input_closed_ = true;
  }

  void graceful_shutdown(std::string shutdown_frame,
                         std::string expected_ack,
                         Deadline deadline,
                         std::chrono::milliseconds escalation_grace) {
    try {
      send_frame(std::move(shutdown_frame), deadline);
      const auto acknowledgement = receive_frame(deadline);
      if (acknowledgement != expected_ack) {
        throw ProcessError("child returned an unexpected shutdown acknowledgement");
      }
      close_input(deadline);
      int exit_code = -1;
      if (!wait_for_exit(deadline, exit_code)) {
        throw ProcessTimeout("child did not exit before the graceful shutdown deadline");
      }
      if (exit_code != 0) {
        throw ProcessError("child exited unsuccessfully after shutdown acknowledgement");
      }
      // A clean engine exit can still leave a descendant in the owned tree.
      // The final group/job sweep both removes it and establishes cleanup.
      terminate_tree(escalation_grace);
    } catch (...) {
      const auto failure = std::current_exception();
      try {
        terminate_tree(escalation_grace);
      } catch (...) {
      }
      std::rethrow_exception(failure);
    }
  }

  void terminate_tree(std::chrono::milliseconds grace) {
    std::lock_guard lifecycle_lock(termination_mutex_);
    if (grace.count() < 0) throw ProcessError("process termination grace cannot be negative");
    if (tree_cleared_) return;
    terminate_native_tree(grace);
    close_input_noexcept();
    join_threads_noexcept();
    close_native_handles();
    tree_cleared_ = true;
    event_condition_.notify_all();
  }

  std::string stderr_snapshot() const { return stderr_.snapshot(); }
  std::uint64_t dropped_stderr_bytes() const { return stderr_.dropped_bytes(); }
  std::uint64_t child_process_id() const noexcept {
#ifdef _WIN32
    return static_cast<std::uint64_t>(process_id_);
#else
    return process_id_ > 0 ? static_cast<std::uint64_t>(process_id_) : 0;
#endif
  }
  bool tree_cleared() const noexcept { return tree_cleared_.load(); }

 private:
  using Clock = IpcChildProcess::Clock;
  using Deadline = IpcChildProcess::Deadline;

  enum class EventKind { Frame, Eof, Error };
  struct Event final {
    EventKind kind = EventKind::Error;
    std::string frame;
    std::string error;
  };

  struct WriteTask final {
    explicit WriteTask(std::string value)
        : body(std::move(value)), completion(promise.get_future()) {}
    std::string body;
    std::promise<void> promise;
    std::future<void> completion;
  };

  void spawn_child() {
#ifdef _WIN32
    spawn_windows();
#else
    spawn_posix();
#endif
  }

#ifdef _WIN32
  void spawn_windows() {
    NativeHandle child_stdin = kInvalidHandle;
    NativeHandle child_stdout = kInvalidHandle;
    NativeHandle child_stderr = kInvalidHandle;
    try {
      if (!make_pipe(child_stdin, stdin_write_) ||
          !make_pipe(stdout_read_, child_stdout) ||
          !make_pipe(stderr_read_, child_stderr)) {
        throw ProcessError("could not create child standard-stream pipes");
      }
      make_non_inheritable(stdin_write_);
      make_non_inheritable(stdout_read_);
      make_non_inheritable(stderr_read_);

      job_ = CreateJobObjectW(nullptr, nullptr);
      if (!job_) throw ProcessError("could not create child process Job Object");
      JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
      limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
      if (!SetInformationJobObject(job_, JobObjectExtendedLimitInformation,
                                   &limits, sizeof(limits))) {
        throw ProcessError("could not configure kill-on-close Job Object");
      }
      DWORD job_flags = 0;
      if (!GetHandleInformation(job_, &job_flags) ||
          (job_flags & HANDLE_FLAG_INHERIT) != 0) {
        throw ProcessError("child Job Object handle is unexpectedly inheritable");
      }

      LPPROC_THREAD_ATTRIBUTE_LIST attributes = nullptr;
      auto storage = make_attribute_storage(2, attributes);
      try {
        if (!UpdateProcThreadAttribute(attributes, 0,
                PROC_THREAD_ATTRIBUTE_JOB_LIST, &job_, sizeof(job_), nullptr, nullptr)) {
          throw ProcessError("could not assign child to Job Object at process creation");
        }
        const HANDLE inherited[] = {child_stdin, child_stdout, child_stderr};
        if (!UpdateProcThreadAttribute(attributes, 0,
                PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                const_cast<HANDLE*>(inherited), sizeof(inherited), nullptr, nullptr)) {
          throw ProcessError("could not restrict inherited child pipe handles");
        }

        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = child_stdin;
        startup.StartupInfo.hStdOutput = child_stdout;
        startup.StartupInfo.hStdError = child_stderr;
        startup.lpAttributeList = attributes;
        PROCESS_INFORMATION process{};
        auto command = make_command_line(config_);
        const auto executable = config_.executable.wstring();
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                            CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                            nullptr, nullptr, &startup.StartupInfo, &process)) {
          throw ProcessError("CreateProcessW failed to start persistent child");
        }
        process_ = process.hProcess;
        process_id_ = process.dwProcessId;
        close_handle(process.hThread);
      } catch (...) {
        DeleteProcThreadAttributeList(attributes);
        throw;
      }
      DeleteProcThreadAttributeList(attributes);
      close_handle(child_stdin);
      close_handle(child_stdout);
      close_handle(child_stderr);
    } catch (...) {
      close_handle(child_stdin);
      close_handle(child_stdout);
      close_handle(child_stderr);
      close_native_handles();
      throw;
    }
  }
#else
  void spawn_posix() {
    int to_child[2]{-1, -1};
    int from_child[2]{-1, -1};
    int error_from_child[2]{-1, -1};
    try {
      make_pipe(to_child);
      make_pipe(from_child);
      make_pipe(error_from_child);

      if (config_.process_guard_executable.empty()) {
        throw ProcessError("POSIX child process guard executable is required");
      }
      std::vector<std::string> guard_arguments;
      guard_arguments.reserve(config_.arguments.size() + 4);
      guard_arguments.push_back(config_.process_guard_executable.string());
      guard_arguments.emplace_back("--pepepow-ipc-child-guard");
      guard_arguments.push_back(std::to_string(static_cast<long long>(getpid())));
      guard_arguments.push_back(config_.executable.string());
      guard_arguments.insert(guard_arguments.end(), config_.arguments.begin(),
                             config_.arguments.end());
      std::vector<char*> guard_argv;
      guard_argv.reserve(guard_arguments.size() + 1);
      for (auto& argument : guard_arguments) guard_argv.push_back(argument.data());
      guard_argv.push_back(nullptr);

      const pid_t parent = getpid();
      const pid_t child = fork();
      if (child < 0) throw ProcessError("fork failed to start persistent child");
      if (child == 0) {
#ifdef __linux__
        if (getppid() != parent) _exit(127);
#endif
        if (setpgid(0, 0) != 0) _exit(127);
        if (dup2(to_child[0], STDIN_FILENO) < 0 ||
            dup2(from_child[1], STDOUT_FILENO) < 0 ||
            dup2(error_from_child[1], STDERR_FILENO) < 0) {
          _exit(127);
        }
        close(to_child[0]); close(to_child[1]);
        close(from_child[0]); close(from_child[1]);
        close(error_from_child[0]); close(error_from_child[1]);
        execv(guard_arguments.front().c_str(), guard_argv.data());
        _exit(127);
      }

      process_id_ = child;
      (void)setpgid(child, child);
      close_handle(to_child[0]);
      close_handle(from_child[1]);
      close_handle(error_from_child[1]);
      stdin_write_ = to_child[1]; to_child[1] = -1;
      stdout_read_ = from_child[0]; from_child[0] = -1;
      stderr_read_ = error_from_child[0]; error_from_child[0] = -1;
      process_group_id_ = child;
    } catch (...) {
      close_handle(to_child[0]); close_handle(to_child[1]);
      close_handle(from_child[0]); close_handle(from_child[1]);
      close_handle(error_from_child[0]); close_handle(error_from_child[1]);
      if (process_id_ > 0) {
        (void)kill(process_id_, SIGKILL);
        int ignored = 0;
        while (waitpid(process_id_, &ignored, 0) < 0 && errno == EINTR) {}
        process_id_ = -1;
      }
      close_native_handles();
      throw;
    }
  }
#endif

  std::size_t read_stdout_some(std::uint8_t* destination, std::size_t size) {
#ifdef _WIN32
    DWORD received = 0;
    const DWORD requested = static_cast<DWORD>(std::min<std::size_t>(
        size, config_.max_pipe_write_chunk_bytes));
    if (!ReadFile(stdout_read_, destination, requested, &received, nullptr)) {
      const auto error = GetLastError();
      if (error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF) return 0;
      throw ProcessError("child stdout pipe read failed");
    }
    return received;
#else
    for (;;) {
      const auto received = read(stdout_read_, destination,
                                 std::min<std::size_t>(size, kPipeChunkBytes));
      if (received < 0 && errno == EINTR) continue;
      if (received < 0) throw ProcessError("child stdout pipe read failed");
      return static_cast<std::size_t>(received);
    }
#endif
  }

  std::size_t read_stderr_some(char* destination, std::size_t size) {
#ifdef _WIN32
    DWORD received = 0;
    const DWORD requested = static_cast<DWORD>(std::min<std::size_t>(size, kPipeChunkBytes));
    if (!ReadFile(stderr_read_, destination, requested, &received, nullptr)) {
      const auto error = GetLastError();
      if (error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF) return 0;
      throw ProcessError("child stderr pipe read failed");
    }
    return received;
#else
    for (;;) {
      const auto received = read(stderr_read_, destination,
                                 std::min<std::size_t>(size, kPipeChunkBytes));
      if (received < 0 && errno == EINTR) continue;
      if (received < 0) throw ProcessError("child stderr pipe read failed");
      return static_cast<std::size_t>(received);
    }
#endif
  }

  std::size_t write_stdin_some(const std::uint8_t* source, std::size_t size) {
#ifdef _WIN32
    DWORD written = 0;
    const DWORD requested = static_cast<DWORD>(std::min<std::size_t>(size, kPipeChunkBytes));
    if (!WriteFile(stdin_write_, source, requested, &written, nullptr)) {
      throw ProcessError("child stdin pipe write failed");
    }
    return written;
#else
    sigset_t previous{};
    bool already_pending = false;
    block_sigpipe(previous, already_pending);
    ssize_t written = -1;
    do {
      written = write(stdin_write_, source, std::min<std::size_t>(
          size, config_.max_pipe_write_chunk_bytes));
    } while (written < 0 && errno == EINTR);
    const int saved_error = errno;
    unblock_sigpipe(previous, already_pending);
    if (written < 0) {
      errno = saved_error;
      throw ProcessError(errno == EPIPE ? "child closed stdin pipe" :
                                            "child stdin pipe write failed");
    }
    return static_cast<std::size_t>(written);
#endif
  }

  void stdout_loop() noexcept {
    try {
      for (;;) {
        auto frame = read_frame([this](std::uint8_t* destination, std::size_t size) {
          return read_stdout_some(destination, size);
        });
        if (!frame) {
          push_event(Event{EventKind::Eof, {}, {}});
          return;
        }
        push_event(Event{EventKind::Frame, std::move(*frame), {}});
      }
    } catch (const std::exception& error) {
      push_event(Event{EventKind::Error, {}, error.what()});
    } catch (...) {
      push_event(Event{EventKind::Error, {}, "unknown child stdout reader failure"});
    }
  }

  void stderr_loop() noexcept {
    try {
      std::array<char, kPipeChunkBytes> buffer{};
      for (;;) {
        const auto count = read_stderr_some(buffer.data(), buffer.size());
        if (count == 0) return;
        stderr_.append(std::string_view(buffer.data(), count));
      }
    } catch (const std::exception& error) {
      push_event(Event{EventKind::Error, {}, error.what()});
    } catch (...) {
      push_event(Event{EventKind::Error, {}, "unknown child stderr reader failure"});
    }
  }

  void writer_loop() noexcept {
    for (;;) {
      std::shared_ptr<WriteTask> task;
      {
        std::unique_lock lock(writer_mutex_);
        writer_condition_.wait(lock, [this] {
          return writer_stopping_ || !writer_queue_.empty();
        });
        if (writer_queue_.empty()) {
          if (writer_stopping_) return;
          continue;
        }
        task = std::move(writer_queue_.front());
        writer_queue_.pop_front();
      }
      try {
        write_frame([this](const std::uint8_t* source, std::size_t size) {
          return write_stdin_some(source, size);
        }, task->body);
        task->promise.set_value();
      } catch (const std::exception& error) {
        try { task->promise.set_exception(std::current_exception()); } catch (...) {}
        push_event(Event{EventKind::Error, {}, error.what()});
        std::lock_guard lock(writer_mutex_);
        writer_stopping_ = true;
        writer_condition_.notify_all();
        return;
      } catch (...) {
        try { task->promise.set_exception(std::current_exception()); } catch (...) {}
        push_event(Event{EventKind::Error, {}, "unknown child stdin writer failure"});
        std::lock_guard lock(writer_mutex_);
        writer_stopping_ = true;
        writer_condition_.notify_all();
        return;
      }
    }
  }

  void push_event(Event event) noexcept {
    try {
      std::lock_guard lock(event_mutex_);
      if (reader_failed_) {
        event_condition_.notify_all();
        return;
      }
      const bool frame_too_large = event.kind == EventKind::Frame &&
          event.frame.size() > kMaxOutputQueueBytes - queued_output_bytes_;
      if (events_.size() >= config_.max_queued_output_frames || frame_too_large) {
        events_.clear();
        queued_output_bytes_ = 0;
        events_.push_back(Event{EventKind::Error, {},
                                "child stdout event queue exceeded its bound"});
        reader_failed_ = true;
      } else {
        if (event.kind == EventKind::Frame) queued_output_bytes_ += event.frame.size();
        if (event.kind == EventKind::Error) reader_failed_ = true;
        events_.push_back(std::move(event));
      }
      event_condition_.notify_all();
    } catch (...) {
      reader_failed_ = true;
      event_condition_.notify_all();
    }
  }

  bool poll_exit(int& exit_code) {
    std::lock_guard lock(reap_mutex_);
    if (process_exited_) {
      exit_code = exit_code_;
      return true;
    }
#ifdef _WIN32
    if (!process_) {
      process_reaped_ = true;
      exit_code_ = -1;
      exit_code = exit_code_;
      return true;
    }
    if (WaitForSingleObject(process_, 0) != WAIT_OBJECT_0) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(process_, &code)) throw ProcessError("could not read child exit code");
    exit_code_ = static_cast<int>(code);
    process_exited_ = true;
    process_reaped_ = true;
#else
    if (process_id_ <= 0) {
      process_reaped_ = true;
      process_exited_ = true;
      exit_code_ = -1;
      exit_code = exit_code_;
      return true;
    }
#ifdef __linux__
    siginfo_t information{};
    const auto result = waitid(P_PID, static_cast<id_t>(process_id_), &information,
                               WEXITED | WNOHANG | WNOWAIT);
    if (result != 0) {
      if (errno == EINTR) return false;
      if (errno == ECHILD) {
        process_reaped_ = true;
        process_exited_ = true;
        exit_code_ = -1;
        exit_code = exit_code_;
        return true;
      }
      throw ProcessError("waitid failed for child process");
    }
    if (information.si_pid == 0) return false;
    if (information.si_code == CLD_EXITED) exit_code_ = information.si_status;
    else if (information.si_code == CLD_KILLED || information.si_code == CLD_DUMPED) {
      exit_code_ = 128 + information.si_status;
    } else {
      exit_code_ = -1;
    }
    process_exited_ = true;  // WNOWAIT keeps the group leader PID pinned for cleanup.
#else
    int status = 0;
    const auto result = waitpid(process_id_, &status, WNOHANG);
    if (result == 0) return false;
    if (result < 0) {
      if (errno == EINTR) return false;
      if (errno == ECHILD) {
        process_reaped_ = true;
        process_exited_ = true;
        exit_code_ = -1;
        exit_code = exit_code_;
        return true;
      }
      throw ProcessError("waitpid failed for child process");
    }
    if (WIFEXITED(status)) exit_code_ = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) exit_code_ = 128 + WTERMSIG(status);
    else exit_code_ = -1;
    process_exited_ = true;
    process_reaped_ = true;
#endif
#endif
    exit_code = exit_code_;
    return true;
  }

  void terminate_native_tree(std::chrono::milliseconds grace) {
#ifdef _WIN32
    if (job_) (void)TerminateJobObject(job_, 1);
    int ignored = 0;
    (void)wait_for_exit(Clock::now() + grace + std::chrono::seconds(2), ignored);
    if (job_) {
      JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
      bool empty = false;
      const auto deadline = Clock::now() + std::chrono::seconds(2);
      while (Clock::now() < deadline) {
        if (!QueryInformationJobObject(job_, JobObjectBasicAccountingInformation,
                                       &accounting, sizeof(accounting), nullptr)) {
          throw ProcessError("could not verify Windows child Job Object state");
        }
        if (accounting.ActiveProcesses == 0) {
          empty = true;
          break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
      if (!empty) {
        (void)TerminateJobObject(job_, 2);
        throw ProcessError("Windows child Job Object did not become empty");
      }
    }
#else
#ifdef __linux__
    {
      std::lock_guard reap_lock(reap_mutex_);
      if (process_reaped_) return;
      if (process_group_id_ > 0) (void)kill(-process_group_id_, SIGTERM);
    }
    if (grace.count() > 0) std::this_thread::sleep_for(grace);
    {
      std::lock_guard reap_lock(reap_mutex_);
      // Linux waitid(WNOWAIT) keeps the guard as a zombie process-group leader
      // until after this signal, so a stale PGID cannot target a reused group.
      if (!process_reaped_ && process_group_id_ > 0) {
        (void)kill(-process_group_id_, SIGKILL);
      }
    }
    const auto reap_deadline = Clock::now() + std::chrono::seconds(2);
    for (;;) {
      {
        std::lock_guard reap_lock(reap_mutex_);
        if (process_reaped_) return;
        if (process_id_ <= 0) {
          process_reaped_ = true;
          process_exited_ = true;
          return;
        }
        int status = 0;
        const auto result = waitpid(process_id_, &status, WNOHANG);
        if (result == process_id_) {
          process_reaped_ = true;
          process_exited_ = true;
          if (WIFEXITED(status)) exit_code_ = WEXITSTATUS(status);
          else if (WIFSIGNALED(status)) exit_code_ = 128 + WTERMSIG(status);
          else exit_code_ = -1;
          return;
        }
        if (result < 0 && errno == ECHILD) {
          process_reaped_ = true;
          process_exited_ = true;
          return;
        }
        if (result < 0 && errno != EINTR) {
          throw ProcessError("waitpid failed while reaping process guard");
        }
      }
      if (Clock::now() >= reap_deadline) {
        throw ProcessError("Linux process guard was not reaped after tree termination");
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
#else
    int ignored = 0;
    {
      std::lock_guard reap_lock(reap_mutex_);
      if (process_reaped_) return;
      if (process_group_id_ > 0) (void)kill(-process_group_id_, SIGTERM);
    }
    if (!wait_for_exit(Clock::now() + grace, ignored)) {
      {
        std::lock_guard reap_lock(reap_mutex_);
        // The unreaped group leader pins its process-group ID, preventing a
        // stale signal from being delivered to a later unrelated process.
        if (!process_reaped_ && process_group_id_ > 0) {
          (void)kill(-process_group_id_, SIGKILL);
        }
      }
      if (!wait_for_exit(Clock::now() + std::chrono::seconds(2), ignored)) {
        {
          std::lock_guard reap_lock(reap_mutex_);
          if (!process_reaped_ && process_id_ > 0) (void)kill(process_id_, SIGKILL);
        }
        if (!wait_for_exit(Clock::now() + std::chrono::seconds(2), ignored)) {
          throw ProcessError("POSIX process guard did not exit after tree termination");
        }
      }
    }
#endif
#endif
  }

  void close_input_noexcept() noexcept {
    {
      std::lock_guard lock(writer_mutex_);
      writer_stopping_ = true;
      for (auto& task : writer_queue_) {
        try {
          task->promise.set_exception(std::make_exception_ptr(
              ProcessError("child stopped before queued write completed")));
        } catch (...) {
        }
      }
      writer_queue_.clear();
    }
    writer_condition_.notify_all();
    close_handle(stdin_write_);
  }

  void join_threads_noexcept() noexcept {
    if (writer_thread_.joinable() && writer_thread_.get_id() != std::this_thread::get_id()) {
      writer_thread_.join();
    }
    if (stdout_thread_.joinable() && stdout_thread_.get_id() != std::this_thread::get_id()) {
      stdout_thread_.join();
    }
    if (stderr_thread_.joinable() && stderr_thread_.get_id() != std::this_thread::get_id()) {
      stderr_thread_.join();
    }
  }

  void close_native_handles() noexcept {
    close_handle(stdin_write_);
    close_handle(stdout_read_);
    close_handle(stderr_read_);
#ifdef _WIN32
    {
      std::lock_guard lock(reap_mutex_);
      close_handle(process_);
    }
    close_handle(job_);
#endif
  }

  void cleanup_noexcept() noexcept {
    if (tree_cleared_) return;
    try {
      terminate_tree(std::chrono::milliseconds(100));
    } catch (...) {
#ifdef _WIN32
      if (job_) (void)TerminateJobObject(job_, 3);
      close_handle(job_);  // kill-on-close is the final Windows containment guard.
#else
#ifdef __linux__
      {
        std::lock_guard reap_lock(reap_mutex_);
        if (process_group_id_ > 0) (void)kill(-process_group_id_, SIGKILL);
        if (!process_reaped_ && process_id_ > 0) {
          int status = 0;
          pid_t result = -1;
          do {
            result = waitpid(process_id_, &status, 0);
          } while (result < 0 && errno == EINTR);
          if (result == process_id_ || (result < 0 && errno == ECHILD)) {
            process_reaped_ = true;
            process_exited_ = true;
          }
        }
      }
#else
      {
        std::lock_guard reap_lock(reap_mutex_);
        if (!process_reaped_ && process_group_id_ > 0) {
          (void)kill(-process_group_id_, SIGKILL);
        }
        if (!process_reaped_ && process_id_ > 0) (void)kill(process_id_, SIGKILL);
      }
      int ignored = 0;
      (void)wait_for_exit(Clock::now() + std::chrono::seconds(1), ignored);
#endif
#endif
      close_input_noexcept();
      join_threads_noexcept();
      close_native_handles();
      tree_cleared_ = true;
    }
  }

  ChildProcessConfig config_;
  BoundedDiagnosticTail stderr_;

#ifdef _WIN32
  NativeHandle process_ = kInvalidHandle;
  NativeHandle job_ = kInvalidHandle;
  DWORD process_id_ = 0;
#else
  pid_t process_id_ = -1;
  pid_t process_group_id_ = -1;
#endif
  NativeHandle stdin_write_ = kInvalidHandle;
  NativeHandle stdout_read_ = kInvalidHandle;
  NativeHandle stderr_read_ = kInvalidHandle;

  mutable std::mutex event_mutex_;
  std::condition_variable event_condition_;
  std::deque<Event> events_;
  std::size_t queued_output_bytes_ = 0;
  std::atomic<bool> reader_failed_{false};

  std::timed_mutex send_mutex_;
  std::mutex writer_mutex_;
  std::condition_variable writer_condition_;
  std::deque<std::shared_ptr<WriteTask>> writer_queue_;
  bool writer_stopping_ = false;
  bool input_closed_ = false;

  std::mutex reap_mutex_;
  std::mutex termination_mutex_;
  bool process_reaped_ = false;
  bool process_exited_ = false;
  int exit_code_ = -1;
  std::atomic<bool> tree_cleared_{false};
  std::thread stdout_thread_;
  std::thread stderr_thread_;
  std::thread writer_thread_;
};

IpcChildProcess::IpcChildProcess(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

std::unique_ptr<IpcChildProcess> IpcChildProcess::launch(ChildProcessConfig config) {
  auto impl = std::make_unique<Impl>(std::move(config));
  impl->start();
  return std::unique_ptr<IpcChildProcess>(new IpcChildProcess(std::move(impl)));
}

IpcChildProcess::~IpcChildProcess() = default;

void IpcChildProcess::send_frame(std::string body, Deadline deadline) {
  impl_->send_frame(std::move(body), deadline);
}

std::string IpcChildProcess::receive_frame(Deadline deadline) {
  return impl_->receive_frame(deadline);
}

bool IpcChildProcess::wait_for_exit(Deadline deadline, int& exit_code) {
  return impl_->wait_for_exit(deadline, exit_code);
}

void IpcChildProcess::close_input(Deadline deadline) {
  impl_->close_input(deadline);
}

void IpcChildProcess::graceful_shutdown(
    std::string shutdown_frame, std::string expected_ack, Deadline deadline,
    std::chrono::milliseconds escalation_grace) {
  impl_->graceful_shutdown(std::move(shutdown_frame), std::move(expected_ack),
                           deadline, escalation_grace);
}

void IpcChildProcess::terminate_tree(std::chrono::milliseconds grace) {
  impl_->terminate_tree(grace);
}

std::string IpcChildProcess::stderr_snapshot() const {
  return impl_->stderr_snapshot();
}

std::uint64_t IpcChildProcess::dropped_stderr_bytes() const {
  return impl_->dropped_stderr_bytes();
}

std::uint64_t IpcChildProcess::child_process_id() const noexcept {
  return impl_->child_process_id();
}

bool IpcChildProcess::tree_cleared() const noexcept { return impl_->tree_cleared(); }

}  // namespace pepepow::cuda_engine_ipc
