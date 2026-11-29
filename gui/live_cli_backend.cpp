#include "live_cli_backend.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QProcessEnvironment>
#include <QRegularExpression>

#include <array>

namespace {
constexpr auto login_environment_name = "PEPEPOW_GUI_LOGIN";

QStringList safe_event_fields() {
  return {
      QStringLiteral("event"), QStringLiteral("transport"),
      QStringLiteral("port"), QStringLiteral("mode"),
      QStringLiteral("continuous"), QStringLiteral("retries"),
      QStringLiteral("response_goal"), QStringLiteral("max_runtime_seconds"),
      QStringLiteral("connection_generation"), QStringLiteral("stage"),
      QStringLiteral("reason"), QStringLiteral("error_code"),
      QStringLiteral("job_id"), QStringLiteral("generation"),
      QStringLiteral("workers"), QStringLiteral("hashes"),
      QStringLiteral("total_hashes"), QStringLiteral("elapsed_ms"),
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
  QObject::connect(&process_, &QProcess::readyReadStandardOutput, this,
                   [this] { consume_stdout(); });
  QObject::connect(&process_, &QProcess::readyReadStandardError, this,
                   [this] { consume_stderr(); });
  QObject::connect(&process_, &QProcess::started, this, [this] {
    finished_callback_sent_ = false;
    if (started_handler_) started_handler_();
  });
  QObject::connect(&process_, &QProcess::finished, this,
                   [this](int exit_code, QProcess::ExitStatus exit_status) {
    consume_stdout();
    consume_stderr();
    if (!stdout_buffer_.trimmed().isEmpty()) process_jsonl_line(stdout_buffer_);
    stdout_buffer_.clear();
    stderr_buffer_.clear();
    if (finished_callback_sent_) return;
    finished_callback_sent_ = true;
    login_for_redaction_.clear();
    if (finished_handler_) finished_handler_(exit_code, exit_status);
  });
  QObject::connect(&process_, &QProcess::errorOccurred, this,
                   [this](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart || finished_callback_sent_) return;
    emit_diagnostic(QCoreApplication::translate(
                        "LiveCliBackend",
                        "Miner process failed to start: %1. Check that bundled runtime DLLs are present and the Microsoft Visual C++ runtime is installed.")
                        .arg(process_.errorString()));
    finished_callback_sent_ = true;
    login_for_redaction_.clear();
    if (finished_handler_) finished_handler_(-1, QProcess::CrashExit);
  });
}

bool LiveCliBackend::start(const LiveCliSettings& settings) {
  if (is_running()) {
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
  login_for_redaction_ = settings.login;
  finished_callback_sent_ = false;
  process_.setProgram(executable.absoluteFilePath());
  process_.setArguments(build_arguments(settings));
  process_.setWorkingDirectory(executable.absolutePath());
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert(QString::fromLatin1(login_environment_name), settings.login);
  process_.setProcessEnvironment(environment);
  process_.start();
  return true;
}

void LiveCliBackend::request_stop() {
  if (!is_running()) return;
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
              << QStringLiteral("--cuda-batch-size") << QString::number(settings.cuda_batch_size);
  }
  return arguments;
}

void LiveCliBackend::consume_stdout() {
  stdout_buffer_.append(process_.readAllStandardOutput());
  qsizetype newline = -1;
  while ((newline = stdout_buffer_.indexOf('\n')) >= 0) {
    const QByteArray line = stdout_buffer_.left(newline).trimmed();
    stdout_buffer_.remove(0, newline + 1);
    if (!line.isEmpty()) process_jsonl_line(line);
  }
}

void LiveCliBackend::consume_stderr() {
  stderr_buffer_.append(process_.readAllStandardError());
  qsizetype newline = -1;
  while ((newline = stderr_buffer_.indexOf('\n')) >= 0) {
    const QString line = QString::fromUtf8(stderr_buffer_.left(newline)).trimmed();
    stderr_buffer_.remove(0, newline + 1);
    if (!line.isEmpty()) emit_diagnostic(line);
  }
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
