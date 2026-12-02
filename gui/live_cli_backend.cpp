#include "live_cli_backend.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTimer>

#include <algorithm>
#include <array>
#include <cstddef>
#include <new>
#include <vector>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifdef Q_OS_WIN
struct WindowsProcessJobState final {
  HANDLE job = nullptr;
  bool job_configured = false;
  STARTUPINFOEXW startup_info{};
  std::vector<std::byte> attribute_storage;
  LPPROC_THREAD_ATTRIBUTE_LIST attribute_list = nullptr;

  bool create_job() {
#ifdef PEPEPOW_PROCESS_TEST_HOOKS
    wchar_t fault_value[2]{};
    if (GetEnvironmentVariableW(L"PEPEPOW_TEST_FAIL_JOB_CREATE", fault_value,
                                static_cast<DWORD>(std::size(fault_value))) > 0)
      return false;
#endif
    if (job && job_configured) return true;
    if (job) {
      if (!CloseHandle(job)) return false;
      job = nullptr;
    }
    job_configured = false;
    job = CreateJobObjectW(nullptr, nullptr);
    if (!job) return false;
    DWORD handle_flags = 0;
    if (!GetHandleInformation(job, &handle_flags) ||
        (handle_flags & HANDLE_FLAG_INHERIT) != 0) {
      CloseHandle(job);
      job = nullptr;
      return false;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                 &limits, sizeof(limits))) {
      CloseHandle(job);
      job = nullptr;
      return false;
    }
    job_configured = true;
    return true;
  }

  bool prepare_creation_attributes() {
#ifdef PEPEPOW_PROCESS_TEST_HOOKS
    wchar_t fault_value[2]{};
    if (GetEnvironmentVariableW(L"PEPEPOW_TEST_FAIL_JOB_ATTRIBUTE", fault_value,
                                static_cast<DWORD>(std::size(fault_value))) > 0)
      return false;
#endif
    if ((!job_configured || !job) && !create_job()) return false;
    if (attribute_list) return false;
    SIZE_T attribute_bytes = 0;
    SetLastError(ERROR_SUCCESS);
    const BOOL queried = InitializeProcThreadAttributeList(
        nullptr, 1, 0, &attribute_bytes);
    if (queried || GetLastError() != ERROR_INSUFFICIENT_BUFFER ||
        attribute_bytes == 0)
      return false;
    try {
      attribute_storage.resize(attribute_bytes);
    } catch (const std::bad_alloc&) {
      attribute_storage.clear();
      return false;
    }
    attribute_list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(
        attribute_storage.data());
    if (!InitializeProcThreadAttributeList(attribute_list, 1, 0,
                                           &attribute_bytes)) {
      attribute_list = nullptr;
      attribute_storage.clear();
      return false;
    }
    if (!UpdateProcThreadAttribute(attribute_list, 0,
            PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof(job), nullptr, nullptr)) {
      DeleteProcThreadAttributeList(attribute_list);
      attribute_list = nullptr;
      attribute_storage.clear();
      return false;
    }
    return true;
  }

  void set_create_process_arguments(
      QProcess::CreateProcessArguments* arguments) {
    startup_info = {};
    startup_info.StartupInfo = *arguments->startupInfo;
    startup_info.StartupInfo.cb = sizeof(STARTUPINFOEXW);
    startup_info.lpAttributeList = attribute_list;
    arguments->startupInfo = &startup_info.StartupInfo;
    arguments->flags |= EXTENDED_STARTUPINFO_PRESENT;
  }

  void release_creation_attributes() {
    if (attribute_list) DeleteProcThreadAttributeList(attribute_list);
    attribute_list = nullptr;
    attribute_storage.clear();
    startup_info = {};
  }

  bool close_job() {
    if (!job) {
      job_configured = false;
      return true;
    }
    if (!CloseHandle(job)) {
      job_configured = false;
      return false;
    }
    job = nullptr;
    job_configured = false;
    return true;
  }

  ~WindowsProcessJobState() {
    release_creation_attributes();
    close_job();
  }
};
#endif

namespace {
constexpr auto login_environment_name = "PEPEPOW_GUI_LOGIN";
constexpr qsizetype maximum_stdout_line_bytes = 64 * 1024;
constexpr qsizetype maximum_stderr_line_bytes = 16 * 1024;
constexpr qint64 maximum_read_chunk_bytes = 8192;
constexpr qint64 maximum_read_turn_bytes = 64 * 1024;

QStringList safe_event_fields() {
  return {
      QStringLiteral("event"), QStringLiteral("session_id"),
      QStringLiteral("event_time_us"), QStringLiteral("transport"),
      QStringLiteral("process_spawn_us"), QStringLiteral("process_runtime_us"),
      QStringLiteral("process_teardown_us"), QStringLiteral("process_exit_code"),
      QStringLiteral("process_exit_status"), QStringLiteral("process_startup_us"),
      QStringLiteral("port"), QStringLiteral("mode"),
      QStringLiteral("connection_setup_us"), QStringLiteral("handshake_us"),
      QStringLiteral("continuous"), QStringLiteral("retries"),
      QStringLiteral("response_goal"), QStringLiteral("max_runtime_seconds"),
      QStringLiteral("connection_generation"), QStringLiteral("stage"),
      QStringLiteral("reason"), QStringLiteral("code"), QStringLiteral("error_code"),
      QStringLiteral("job_id"), QStringLiteral("job_generation"),
      QStringLiteral("generation"), QStringLiteral("share_correlation_id"),
      QStringLiteral("outcome"), QStringLiteral("clean_jobs"),
      QStringLiteral("repeated_notification"), QStringLiteral("difficulty"),
      QStringLiteral("applied"),
      QStringLiteral("workers"), QStringLiteral("hashes"),
      QStringLiteral("total_hashes"), QStringLiteral("elapsed_ms"),
      QStringLiteral("backend_wall_us"), QStringLiteral("job_prepare_us"),
      QStringLiteral("search_window_us"), QStringLiteral("worker_execution_us"),
      QStringLiteral("job_wait_us"), QStringLiteral("unclassified_search_window_us"),
      QStringLiteral("measured_overlap_us"), QStringLiteral("timing_overlap_policy"),
      QStringLiteral("timing_overlap_notes"), QStringLiteral("gpu_timing_overlap"),
      QStringLiteral("timing_accounting_status"),
      QStringLiteral("socket_poll_interval_samples"),
      QStringLiteral("worker_socket_poll_wait_us"), QStringLiteral("cpu_search_us"),
      QStringLiteral("active_search_us"), QStringLiteral("active_search_rate_hps"),
      QStringLiteral("average_active_search_rate_hps"),
      QStringLiteral("active_search_timing_status"),
      QStringLiteral("cuda_child_startup_us"), QStringLiteral("cuda_child_wait_us"),
      QStringLiteral("cuda_child_cleanup_us"),
      QStringLiteral("cuda_process_wall_us"),
      QStringLiteral("cuda_result_read_decode_us"), QStringLiteral("cuda_job_prepare_us"),
      QStringLiteral("gpu_kernel_us"), QStringLiteral("host_to_device_us"),
      QStringLiteral("device_to_host_us"),
      QStringLiteral("engine_cpu_candidate_recheck_us"),
      QStringLiteral("parent_cpu_candidate_recheck_us"),
      QStringLiteral("submit_schedule_wait_us"), QStringLiteral("submit_response_wait_us"),
      QStringLiteral("planned_backoff_us"), QStringLiteral("actual_backoff_us"),
      QStringLiteral("local_hashrate"), QStringLiteral("average_local_hashrate"),
      QStringLiteral("local_hashrate_hps"),
      QStringLiteral("difficulty_weighted_accepted_hashrate_hps"),
      QStringLiteral("accepted_wire_difficulty_sum"),
      QStringLiteral("accepted"), QStringLiteral("rejected"),
      QStringLiteral("elapsed_seconds"), QStringLiteral("count"),
      QStringLiteral("wire_difficulty"), QStringLiteral("stop_reason"),
      QStringLiteral("cpu_recheck"),
      QStringLiteral("pool_errors"), QStringLiteral("stale_candidates"),
      QStringLiteral("invalid"), QStringLiteral("class"),
      QStringLiteral("responses"), QStringLiteral("attempt"),
      QStringLiteral("backoff_ms"), QStringLiteral("device"),
      QStringLiteral("cuda_engine_mode"), QStringLiteral("persistent_cuda_request"),
      QStringLiteral("simulated")};
}

}  // namespace

LiveCliBackend::LiveCliBackend(EventHandler event_handler,
                               DiagnosticHandler diagnostic_handler,
                               StateHandler started_handler,
                               FinishedHandler finished_handler,
                               QObject* parent)
    : QObject(parent), event_handler_(std::move(event_handler)),
      diagnostic_handler_(std::move(diagnostic_handler)),
      started_handler_(std::move(started_handler)),
      finished_handler_(std::move(finished_handler)), process_(this) {
#ifdef Q_OS_WIN
  windows_process_job_ = std::make_unique<WindowsProcessJobState>();
  (void)windows_process_job_->create_job();
  process_.setCreateProcessArgumentsModifier(
      [this](QProcess::CreateProcessArguments* arguments) {
        windows_process_job_->set_create_process_arguments(arguments);
      });
#endif
}

LiveCliBackend::~LiveCliBackend() {
  disconnect_session_connections();
#ifdef Q_OS_WIN
  // Close containment while QProcess is still alive, but detach callbacks first
  // so teardown cannot dispatch a stale session signal into a dying backend.
  if (windows_process_job_) (void)windows_process_job_->close_job();
#endif
}

void LiveCliBackend::disconnect_session_connections() {
  for (const auto& connection : session_connections_)
    QObject::disconnect(connection);
  session_connections_.clear();
}

bool LiveCliBackend::start(const LiveCliSettings& settings) {
  cuda_process_guard_path_.clear();
  if (is_running() || session_finishing_) {
    emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "A miner process is already running."));
    return false;
  }
  if (!stop_directory_.isValid()) {
    emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "Cannot create a private stop-file directory."));
    return false;
  }
  const QString program = settings.device == QStringLiteral("cuda")
                              ? settings.cuda_executable : settings.cpu_executable;
  const QFileInfo executable(program);
  if (program.trimmed().isEmpty() || !executable.isFile()) {
    emit_diagnostic(QCoreApplication::translate(
        "LiveCliBackend",
        "Select an existing miner executable for this device or keep it in the Alpha bundle's bin folder."));
    return false;
  }
  if (settings.endpoint.trimmed().isEmpty() || settings.login.trimmed().isEmpty()) {
    emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "Endpoint and public payout address are required."));
    return false;
  }
  static const QRegularExpression extranonce2_pattern(
      QStringLiteral("^(?:[0-9A-Fa-f]{2}){1,32}$"));
  if (!extranonce2_pattern.match(settings.extranonce2.trimmed()).hasMatch()) {
    emit_diagnostic(QCoreApplication::translate(
        "LiveCliBackend", "Initial extranonce2 must contain 1 to 32 bytes of hexadecimal data."));
    return false;
  }
  if (settings.mode != QStringLiteral("POOL") && settings.mode != QStringLiteral("SOLO")) {
    emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "Select POOL or SOLO mode."));
    return false;
  }
  if (settings.device == QStringLiteral("cuda")) {
    if (settings.cuda_engine_mode != QStringLiteral("one-shot") &&
        settings.cuda_engine_mode != QStringLiteral("persistent")) {
      emit_diagnostic(QCoreApplication::translate(
          "LiveCliBackend", "Select one-shot or persistent CUDA engine mode."));
      return false;
    }
    if (!QFileInfo(settings.cuda_engine).isFile()) {
      emit_diagnostic(QCoreApplication::translate(
          "LiveCliBackend",
          "CUDA engine executable was not found. Keep it beside the Desktop Alpha app or choose it with Browse."));
      return false;
    }
    if (!QFileInfo(settings.cpu_oracle).isFile()) {
      emit_diagnostic(QCoreApplication::translate(
          "LiveCliBackend",
          "CPU recheck executable was not found. Keep it beside the Desktop Alpha app or choose it with Browse."));
      return false;
    }
#ifndef Q_OS_WIN
    if (settings.cuda_engine_mode == QStringLiteral("persistent")) {
      const auto guard_path = QDir(QFileInfo(settings.cuda_executable).absolutePath())
          .filePath(QStringLiteral("pepepow-v014-ipc-child-guard"));
      const QFileInfo guard(guard_path);
      if (!guard.isFile() || !guard.isExecutable()) {
        emit_diagnostic(QCoreApplication::translate(
            "LiveCliBackend",
            "Persistent CUDA requires an executable pepepow-v014-ipc-child-guard beside the selected CUDA miner."));
        return false;
      }
      cuda_process_guard_path_ = guard.absoluteFilePath();
    }
#endif
  } else if (settings.device != QStringLiteral("cpu")) {
    emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "Select CPU or NVIDIA CUDA."));
    return false;
  }
  if (settings.threads < 1 || settings.threads > 256 ||
      settings.retries < 0 || settings.retries > 10 ||
      (!settings.continuous &&
       (settings.response_goal < 1 || settings.response_goal > 10000 ||
        settings.max_runtime_seconds < 10 || settings.max_runtime_seconds > 604800)) ||
      settings.submit_interval_ms < 100 || settings.submit_interval_ms > 10000 ||
      settings.cuda_batch_size < 1 || settings.cuda_batch_size > 256) {
    emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "One or more resource limits are outside CLI bounds."));
    return false;
  }

  stop_file_path_ = QDir(stop_directory_.path()).filePath(QStringLiteral("stop.request"));
  if (QFileInfo::exists(stop_file_path_) && !QFile::remove(stop_file_path_)) {
    emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "Cannot clear a stale stop request."));
    return false;
  }
  stdout_buffer_.clear();
  stderr_buffer_.clear();
  discarding_stdout_line_ = false;
  discarding_stderr_line_ = false;
  disconnect_session_connections();
  process_lifetime_timer_.start();
  stop_request_elapsed_us_ = -1;
  login_for_redaction_ = settings.login;
  finished_callback_sent_ = false;
  process_.setProgram(executable.absoluteFilePath());
  process_.setArguments(build_arguments(settings));
  process_.setWorkingDirectory(executable.absolutePath());
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert(QString::fromLatin1(login_environment_name), settings.login);
  process_.setProcessEnvironment(environment);
#ifdef Q_OS_WIN
  if (!windows_process_job_ || !windows_process_job_->create_job()) {
    emit_diagnostic(QCoreApplication::translate(
        "LiveCliBackend",
        "Could not create a miner process containment job."));
    login_for_redaction_.clear();
    return false;
  }
  if (!windows_process_job_->prepare_creation_attributes()) {
    emit_diagnostic(QCoreApplication::translate(
        "LiveCliBackend",
        "Could not prepare miner process containment."));
    login_for_redaction_.clear();
    return false;
  }
#endif

  ++session_generation_;
  if (session_generation_ == 0) ++session_generation_;
  const auto generation = session_generation_;
  finished_callback_sent_ = false;
  process_started_ = false;
  session_connections_.push_back(QObject::connect(
      &process_, &QProcess::readyReadStandardOutput, this,
      [this, generation] {
        if (generation == session_generation_) consume_stdout();
      }));
  session_connections_.push_back(QObject::connect(
      &process_, &QProcess::readyReadStandardError, this,
      [this, generation] {
        if (generation == session_generation_) consume_stderr();
      }));
  session_connections_.push_back(QObject::connect(
      &process_, &QProcess::started, this, [this, generation] {
        if (generation != session_generation_) return;
        process_started_ = true;
#ifdef Q_OS_WIN
        windows_process_job_->release_creation_attributes();
#endif
        if (event_handler_) event_handler_(QJsonObject{
            {QStringLiteral("event"), QStringLiteral("process_lifecycle")},
            {QStringLiteral("process_spawn_us"),
             process_lifetime_timer_.nsecsElapsed() / 1000}});
        if (generation == session_generation_ && started_handler_)
          started_handler_();
      }));
  session_connections_.push_back(QObject::connect(
      &process_, &QProcess::finished, this,
      [this, generation](int exit_code, QProcess::ExitStatus exit_status) {
        if (generation != session_generation_ || finished_callback_sent_) return;
        session_finishing_ = true;
        finished_callback_sent_ = true;
#ifdef Q_OS_WIN
        // The CLI may exit while a child (for example the CUDA engine) survives.
        // Closing this kill-on-close job handle cleans up only this miner process tree.
        if (!windows_process_job_->close_job())
          emit_diagnostic(QCoreApplication::translate(
              "LiveCliBackend",
              "Could not close miner containment job; child cleanup may be incomplete."));
#endif
        process_.setReadChannel(QProcess::StandardOutput);
        while (process_.bytesAvailable() > 0) consume_stdout();
        while (true) {
          process_.setReadChannel(QProcess::StandardError);
          if (process_.bytesAvailable() <= 0) break;
          consume_stderr();
        }
        process_.setReadChannel(QProcess::StandardOutput);
        if (!discarding_stdout_line_ && !stdout_buffer_.trimmed().isEmpty())
          process_jsonl_line(stdout_buffer_);
        if (!discarding_stderr_line_ && !stderr_buffer_.trimmed().isEmpty())
          emit_diagnostic(QString::fromUtf8(stderr_buffer_).trimmed());
        stdout_buffer_.clear();
        stderr_buffer_.clear();
        discarding_stdout_line_ = false;
        discarding_stderr_line_ = false;
        if (event_handler_) {
          QJsonObject lifecycle{
              {QStringLiteral("event"), QStringLiteral("process_lifecycle")},
              {QStringLiteral("process_runtime_us"),
               process_lifetime_timer_.nsecsElapsed() / 1000},
              {QStringLiteral("process_exit_code"), exit_code},
              {QStringLiteral("process_exit_status"), static_cast<int>(exit_status)}};
          if (stop_request_elapsed_us_ >= 0)
            lifecycle.insert(QStringLiteral("process_teardown_us"),
                process_lifetime_timer_.nsecsElapsed() / 1000 - stop_request_elapsed_us_);
          event_handler_(lifecycle);
        }
        login_for_redaction_.clear();
        disconnect_session_connections();
        session_finishing_ = false;
        if (generation == session_generation_ && finished_handler_)
          finished_handler_(exit_code, exit_status);
      }));
  session_connections_.push_back(QObject::connect(
      &process_, &QProcess::errorOccurred, this,
      [this, generation](QProcess::ProcessError error) {
        if (generation != session_generation_ ||
            error != QProcess::FailedToStart || finished_callback_sent_)
          return;
        session_finishing_ = true;
        finished_callback_sent_ = true;
#ifdef Q_OS_WIN
        windows_process_job_->release_creation_attributes();
        if (!windows_process_job_->close_job())
          emit_diagnostic(QCoreApplication::translate(
              "LiveCliBackend",
              "Could not close miner containment job; child cleanup may be incomplete."));
#endif
        emit_diagnostic(QCoreApplication::translate(
                            "LiveCliBackend",
                            "Miner process failed to start: %1")
                            .arg(process_.errorString()));
        login_for_redaction_.clear();
        disconnect_session_connections();
        session_finishing_ = false;
        if (generation == session_generation_ && finished_handler_)
          finished_handler_(-1, QProcess::CrashExit);
      }));
  process_.start();
  return process_started_ || process_.state() != QProcess::NotRunning;
}

void LiveCliBackend::request_stop() {
  if (!is_running()) return;
  if (stop_request_elapsed_us_ < 0)
    stop_request_elapsed_us_ = process_lifetime_timer_.nsecsElapsed() / 1000;
  QFile stop_file(stop_file_path_);
  if (!stop_file.open(QIODevice::WriteOnly)) {
    emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "Could not request cooperative stop; miner is still running."));
    return;
  }
  stop_file.close();
  emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "Cooperative stop requested."));
}

bool LiveCliBackend::is_running() const {
  return process_.state() != QProcess::NotRunning;
}

QStringList LiveCliBackend::build_arguments(const LiveCliSettings& settings) const {
  QStringList arguments{
      QStringLiteral("--mine"),
      QStringLiteral("--endpoint"), settings.endpoint.trimmed(),
      QStringLiteral("--login-env"), QString::fromLatin1(login_environment_name),
      QStringLiteral("--extranonce2"), settings.extranonce2.trimmed(),
      QStringLiteral("--mode"), settings.mode,
      QStringLiteral("--threads"), QString::number(settings.threads),
      QStringLiteral("--retries"), QString::number(settings.retries),
      QStringLiteral("--submit-interval-ms"), QString::number(settings.submit_interval_ms),
      QStringLiteral("--stop-file"), stop_file_path_};
  if (settings.continuous) {
    arguments << QStringLiteral("--continuous");
  } else {
    arguments << QStringLiteral("--responses") << QString::number(settings.response_goal)
              << QStringLiteral("--max-runtime-seconds")
              << QString::number(settings.max_runtime_seconds);
  }
  if (settings.device == QStringLiteral("cuda")) {
    arguments << QStringLiteral("--device") << QStringLiteral("cuda")
              << QStringLiteral("--cuda-engine") << QFileInfo(settings.cuda_engine).absoluteFilePath()
              << QStringLiteral("--cpu-oracle") << QFileInfo(settings.cpu_oracle).absoluteFilePath()
              << QStringLiteral("--cuda-batch-size") << QString::number(settings.cuda_batch_size)
              << QStringLiteral("--cuda-engine-mode") << settings.cuda_engine_mode;
#ifndef Q_OS_WIN
    if (settings.cuda_engine_mode == QStringLiteral("persistent")) {
      arguments << QStringLiteral("--cuda-process-guard") << cuda_process_guard_path_;
    }
#endif
  }
  return arguments;
}

void LiveCliBackend::consume_stdout() {
  process_.setReadChannel(QProcess::StandardOutput);
  qint64 read_this_turn = 0;
  while (process_.bytesAvailable() > 0 && read_this_turn < maximum_read_turn_bytes) {
    const auto amount = (std::min)(maximum_read_chunk_bytes,
        (std::min)(process_.bytesAvailable(), maximum_read_turn_bytes - read_this_turn));
    const QByteArray chunk = process_.read(amount);
    if (chunk.isEmpty()) break;
    read_this_turn += chunk.size();
    qsizetype offset = 0;
    while (offset < chunk.size()) {
      if (discarding_stdout_line_) {
        const auto newline = chunk.indexOf('\n', offset);
        if (newline < 0) break;
        offset = newline + 1;
        discarding_stdout_line_ = false;
        continue;
      }
      const auto newline = chunk.indexOf('\n', offset);
      const auto end = newline < 0 ? chunk.size() : newline;
      const auto segment_size = end - offset;
      if (stdout_buffer_.size() + segment_size > maximum_stdout_line_bytes) {
        stdout_buffer_.clear();
        discarding_stdout_line_ = newline < 0;
        emit_diagnostic(QCoreApplication::translate(
            "LiveCliBackend", "Oversized miner JSONL line suppressed."));
        offset = newline < 0 ? chunk.size() : newline + 1;
        continue;
      }
      stdout_buffer_.append(chunk.constData() + offset, segment_size);
      if (newline < 0) break;
      const QByteArray line = stdout_buffer_.trimmed();
      stdout_buffer_.clear();
      offset = newline + 1;
      if (!line.isEmpty()) process_jsonl_line(line);
    }
  }
  if (process_.bytesAvailable() > 0)
    QTimer::singleShot(0, this, [this] { consume_stdout(); });
}

void LiveCliBackend::consume_stderr() {
  process_.setReadChannel(QProcess::StandardError);
  qint64 read_this_turn = 0;
  while (process_.bytesAvailable() > 0 && read_this_turn < maximum_read_turn_bytes) {
    const auto amount = (std::min)(maximum_read_chunk_bytes,
        (std::min)(process_.bytesAvailable(), maximum_read_turn_bytes - read_this_turn));
    const QByteArray chunk = process_.read(amount);
    if (chunk.isEmpty()) break;
    read_this_turn += chunk.size();
    qsizetype offset = 0;
    while (offset < chunk.size()) {
      if (discarding_stderr_line_) {
        const auto newline = chunk.indexOf('\n', offset);
        if (newline < 0) break;
        offset = newline + 1;
        discarding_stderr_line_ = false;
        continue;
      }
      const auto newline = chunk.indexOf('\n', offset);
      const auto end = newline < 0 ? chunk.size() : newline;
      const auto segment_size = end - offset;
      if (stderr_buffer_.size() + segment_size > maximum_stderr_line_bytes) {
        stderr_buffer_.clear();
        discarding_stderr_line_ = newline < 0;
        emit_diagnostic(QCoreApplication::translate(
            "LiveCliBackend", "Oversized miner diagnostic line suppressed."));
        offset = newline < 0 ? chunk.size() : newline + 1;
        continue;
      }
      stderr_buffer_.append(chunk.constData() + offset, segment_size);
      if (newline < 0) break;
      const QString line = QString::fromUtf8(stderr_buffer_).trimmed();
      stderr_buffer_.clear();
      offset = newline + 1;
      if (!line.isEmpty()) emit_diagnostic(line);
    }
  }
  const bool more_stderr = process_.bytesAvailable() > 0;
  process_.setReadChannel(QProcess::StandardOutput);
  if (more_stderr)
    QTimer::singleShot(0, this, [this] { consume_stderr(); });
}

void LiveCliBackend::process_jsonl_line(const QByteArray& line) {
  QJsonParseError parse_error{};
  const auto document = QJsonDocument::fromJson(line, &parse_error);
  if (parse_error.error != QJsonParseError::NoError || !document.isObject()) {
    emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "Miner emitted malformed JSONL; output line suppressed."));
    return;
  }
  const auto input = document.object();
  QJsonObject safe;
  for (const auto& key : safe_event_fields()) {
    if (input.contains(key)) safe.insert(key, input.value(key));
  }
  if (safe.value(QStringLiteral("event")).toString().isEmpty()) {
    emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "Miner emitted an event without a name; output line suppressed."));
    return;
  }
  safe.insert(QStringLiteral("backend"), QStringLiteral("cli"));
  const auto serialized = redact(QString::fromUtf8(
      QJsonDocument(safe).toJson(QJsonDocument::Compact)));
  QJsonParseError safe_error{};
  const auto safe_document = QJsonDocument::fromJson(serialized.toUtf8(), &safe_error);
  if (safe_error.error != QJsonParseError::NoError || !safe_document.isObject()) {
    emit_diagnostic(QCoreApplication::translate("LiveCliBackend", "Miner event was suppressed by the local redactor."));
    return;
  }
  if (event_handler_) event_handler_(safe_document.object());
}

void LiveCliBackend::emit_diagnostic(const QString& message) {
  if (diagnostic_handler_) diagnostic_handler_(redact(message));
}

QString LiveCliBackend::redact(QString value) const {
  if (!login_for_redaction_.isEmpty())
    value.replace(login_for_redaction_, QStringLiteral("[redacted]"), Qt::CaseSensitive);
  return value;
}
