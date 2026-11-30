#pragma once

#include <QJsonObject>
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTemporaryDir>

#include <functional>

struct LiveCliSettings {
  QString endpoint;
  QString login;
  QString extranonce2 = QStringLiteral("00000000");
  QString mode;
  QString device;
  QString cpu_executable;
  QString cuda_executable;
  QString cuda_engine;
  QString cpu_oracle;
  int threads = 1;
  bool continuous = true;
  int retries = 10;
  int response_goal = 10;
  int max_runtime_seconds = 600;
  int submit_interval_ms = 1000;
  int cuda_batch_size = 128;
};

class LiveCliBackend final : public QObject {
 public:
  using EventHandler = std::function<void(const QJsonObject&)>;
  using DiagnosticHandler = std::function<void(const QString&)>;
  using StateHandler = std::function<void()>;
  using FinishedHandler = std::function<void(int, QProcess::ExitStatus)>;

  LiveCliBackend(EventHandler event_handler, DiagnosticHandler diagnostic_handler,
                 StateHandler started_handler, FinishedHandler finished_handler,
                 QObject* parent = nullptr);

  bool start(const LiveCliSettings& settings);
  void request_stop();
  bool is_running() const;

 private:
  void consume_stdout();
  void consume_stderr();
  void process_jsonl_line(const QByteArray& line);
  void emit_diagnostic(const QString& message);
  QString redact(QString value) const;
  QStringList build_arguments(const LiveCliSettings& settings) const;

  EventHandler event_handler_;
  DiagnosticHandler diagnostic_handler_;
  StateHandler started_handler_;
  FinishedHandler finished_handler_;
  QProcess process_;
  QTemporaryDir stop_directory_;
  QByteArray stdout_buffer_;
  QByteArray stderr_buffer_;
  QString login_for_redaction_;
  QString stop_file_path_;
  bool finished_callback_sent_ = false;
  bool discarding_stdout_line_ = false;
  bool discarding_stderr_line_ = false;
  QElapsedTimer process_lifetime_timer_;
  qint64 stop_request_elapsed_us_ = -1;
};
