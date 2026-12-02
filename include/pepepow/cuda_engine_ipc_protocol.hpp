#pragma once

#include "pepepow/cuda_engine_ipc_frame.hpp"
#include "pepepow/cuda_engine_ipc_telemetry.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace pepepow::cuda_engine_ipc {

inline constexpr std::size_t kMaxEngineInstanceIdBytes = 128;
inline constexpr std::size_t kMaxJobIdBytes = 256;
inline constexpr std::size_t kMaxJsonDepth = 16;
inline constexpr std::size_t kMaxJsonNodes = 16'384;
inline constexpr std::size_t kMaxObjectFields = 64;
inline constexpr std::size_t kMaxArrayItems = 4'096;
inline constexpr std::uint64_t kNonceSpace = std::uint64_t{1} << 32;

class ProtocolError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

class BackpressureError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

namespace protocol_detail {

enum class JsonKind { Null, Boolean, Number, String, Array, Object };

struct JsonValue final {
  JsonKind kind = JsonKind::Null;
  bool boolean = false;
  std::string scalar;
  std::vector<JsonValue> array;
  std::map<std::string, JsonValue, std::less<>> object;
};

inline bool valid_utf8(std::string_view text) noexcept {
  std::size_t i = 0;
  while (i < text.size()) {
    const auto a = static_cast<unsigned char>(text[i]);
    if (a <= 0x7f) {
      ++i;
      continue;
    }
    if (a >= 0xc2 && a <= 0xdf) {
      if (i + 1 >= text.size()) return false;
      const auto b = static_cast<unsigned char>(text[i + 1]);
      if (b < 0x80 || b > 0xbf) return false;
      i += 2;
      continue;
    }
    if (a >= 0xe0 && a <= 0xef) {
      if (i + 2 >= text.size()) return false;
      const auto b = static_cast<unsigned char>(text[i + 1]);
      const auto c = static_cast<unsigned char>(text[i + 2]);
      if (c < 0x80 || c > 0xbf) return false;
      if ((a == 0xe0 && (b < 0xa0 || b > 0xbf)) ||
          (a == 0xed && (b < 0x80 || b > 0x9f)) ||
          ((a != 0xe0 && a != 0xed) && (b < 0x80 || b > 0xbf)))
        return false;
      i += 3;
      continue;
    }
    if (a >= 0xf0 && a <= 0xf4) {
      if (i + 3 >= text.size()) return false;
      const auto b = static_cast<unsigned char>(text[i + 1]);
      const auto c = static_cast<unsigned char>(text[i + 2]);
      const auto d = static_cast<unsigned char>(text[i + 3]);
      if (c < 0x80 || c > 0xbf || d < 0x80 || d > 0xbf) return false;
      if ((a == 0xf0 && (b < 0x90 || b > 0xbf)) ||
          (a == 0xf4 && (b < 0x80 || b > 0x8f)) ||
          ((a != 0xf0 && a != 0xf4) && (b < 0x80 || b > 0xbf)))
        return false;
      i += 4;
      continue;
    }
    return false;
  }
  return true;
}

inline void append_utf8(std::string& output, std::uint32_t codepoint) {
  if (codepoint <= 0x7f) {
    output.push_back(static_cast<char>(codepoint));
  } else if (codepoint <= 0x7ff) {
    output.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
    output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
  } else if (codepoint <= 0xffff) {
    output.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
    output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
    output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
  } else {
    output.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
    output.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
    output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
    output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
  }
}

inline void validate_engine_id(std::string_view value) {
  if (value.empty() || value.size() > kMaxEngineInstanceIdBytes) {
    throw ProtocolError("engine instance ID is outside its permitted bound");
  }
  for (const unsigned char c : value) {
    if (c < 0x21 || c > 0x7e) {
      throw ProtocolError("engine instance ID must be printable ASCII");
    }
  }
}

inline void validate_job_id(std::string_view value) {
  if (value.empty() || value.size() > kMaxJobIdBytes || !valid_utf8(value)) {
    throw ProtocolError("job ID is outside its permitted bound");
  }
  for (const unsigned char c : value) {
    if (c < 0x20 || c == 0x7f) {
      throw ProtocolError("job ID contains a control character");
    }
  }
}

class JsonParser final {
 public:
  explicit JsonParser(std::string_view input) : input_(input) {}

  JsonValue parse() {
    if (input_.empty() || input_.size() > kMaxFrameBytes) {
      throw ProtocolError("JSON body is outside the permitted bound");
    }
    if (!valid_utf8(input_)) throw ProtocolError("JSON body is not valid UTF-8");
    skip_space();
    auto value = parse_value(0);
    skip_space();
    if (position_ != input_.size()) throw ProtocolError("trailing JSON data");
    return value;
  }

 private:
  static bool is_digit(char value) noexcept {
    return value >= '0' && value <= '9';
  }

  static int hex_value(char value) noexcept {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
  }

  void skip_space() noexcept {
    while (position_ < input_.size()) {
      const char value = input_[position_];
      if (value != ' ' && value != '\t' && value != '\r' && value != '\n') break;
      ++position_;
    }
  }

  bool consume(char value) noexcept {
    if (position_ >= input_.size() || input_[position_] != value) return false;
    ++position_;
    return true;
  }

  void expect(char value) {
    if (!consume(value)) throw ProtocolError("malformed JSON syntax");
  }

  JsonValue parse_value(std::size_t depth) {
    if (depth > kMaxJsonDepth || ++nodes_ > kMaxJsonNodes) {
      throw ProtocolError("JSON structure exceeds the permitted bound");
    }
    skip_space();
    if (position_ >= input_.size()) throw ProtocolError("truncated JSON value");
    const char first = input_[position_];
    if (first == '{') return parse_object(depth);
    if (first == '[') return parse_array(depth);
    if (first == '"') {
      JsonValue value;
      value.kind = JsonKind::String;
      value.scalar = parse_string();
      return value;
    }
    if (first == 't') return parse_literal("true", JsonKind::Boolean, true);
    if (first == 'f') return parse_literal("false", JsonKind::Boolean, false);
    if (first == 'n') return parse_literal("null", JsonKind::Null, false);
    if (first == '-' || is_digit(first)) return parse_number();
    throw ProtocolError("invalid JSON value");
  }

  JsonValue parse_literal(std::string_view literal, JsonKind kind, bool boolean) {
    if (input_.substr(position_, literal.size()) != literal) {
      throw ProtocolError("invalid JSON literal");
    }
    position_ += literal.size();
    JsonValue value;
    value.kind = kind;
    value.boolean = boolean;
    return value;
  }

  std::uint32_t parse_hex_quad() {
    if (position_ + 4 > input_.size()) throw ProtocolError("truncated JSON escape");
    std::uint32_t result = 0;
    for (unsigned i = 0; i < 4; ++i) {
      const int digit = hex_value(input_[position_++]);
      if (digit < 0) throw ProtocolError("invalid JSON unicode escape");
      result = (result << 4) | static_cast<std::uint32_t>(digit);
    }
    return result;
  }

  std::string parse_string() {
    expect('"');
    std::string result;
    while (position_ < input_.size()) {
      const unsigned char value = static_cast<unsigned char>(input_[position_++]);
      if (value == '"') return result;
      if (value < 0x20) throw ProtocolError("unescaped control character in JSON string");
      if (value != '\\') {
        result.push_back(static_cast<char>(value));
        continue;
      }
      if (position_ >= input_.size()) throw ProtocolError("truncated JSON escape");
      const char escaped = input_[position_++];
      switch (escaped) {
        case '"': result.push_back('"'); break;
        case '\\': result.push_back('\\'); break;
        case '/': result.push_back('/'); break;
        case 'b': result.push_back('\b'); break;
        case 'f': result.push_back('\f'); break;
        case 'n': result.push_back('\n'); break;
        case 'r': result.push_back('\r'); break;
        case 't': result.push_back('\t'); break;
        case 'u': {
          auto codepoint = parse_hex_quad();
          if (codepoint >= 0xd800 && codepoint <= 0xdbff) {
            if (position_ + 2 > input_.size() || input_[position_] != '\\' ||
                input_[position_ + 1] != 'u') {
              throw ProtocolError("unpaired JSON high surrogate");
            }
            position_ += 2;
            const auto low = parse_hex_quad();
            if (low < 0xdc00 || low > 0xdfff) {
              throw ProtocolError("invalid JSON surrogate pair");
            }
            codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (low - 0xdc00);
          } else if (codepoint >= 0xdc00 && codepoint <= 0xdfff) {
            throw ProtocolError("unpaired JSON low surrogate");
          }
          append_utf8(result, codepoint);
          break;
        }
        default: throw ProtocolError("invalid JSON escape");
      }
    }
    throw ProtocolError("unterminated JSON string");
  }

  JsonValue parse_number() {
    const auto start = position_;
    consume('-');
    if (position_ >= input_.size()) throw ProtocolError("truncated JSON number");
    if (input_[position_] == '0') {
      ++position_;
      if (position_ < input_.size() && is_digit(input_[position_])) {
        throw ProtocolError("leading zero in JSON number");
      }
    } else {
      if (input_[position_] < '1' || input_[position_] > '9') {
        throw ProtocolError("invalid JSON number");
      }
      while (position_ < input_.size() && is_digit(input_[position_])) ++position_;
    }
    if (consume('.')) {
      const auto fraction = position_;
      while (position_ < input_.size() && is_digit(input_[position_])) ++position_;
      if (fraction == position_) throw ProtocolError("invalid JSON fraction");
    }
    if (position_ < input_.size() &&
        (input_[position_] == 'e' || input_[position_] == 'E')) {
      ++position_;
      if (position_ < input_.size() &&
          (input_[position_] == '+' || input_[position_] == '-')) ++position_;
      const auto exponent = position_;
      while (position_ < input_.size() && is_digit(input_[position_])) ++position_;
      if (exponent == position_) throw ProtocolError("invalid JSON exponent");
    }
    JsonValue value;
    value.kind = JsonKind::Number;
    value.scalar = std::string(input_.substr(start, position_ - start));
    return value;
  }

  JsonValue parse_array(std::size_t depth) {
    expect('[');
    JsonValue value;
    value.kind = JsonKind::Array;
    skip_space();
    if (consume(']')) return value;
    for (;;) {
      if (value.array.size() >= kMaxArrayItems) {
        throw ProtocolError("JSON array exceeds the permitted bound");
      }
      value.array.push_back(parse_value(depth + 1));
      skip_space();
      if (consume(']')) return value;
      expect(',');
      skip_space();
    }
  }

  JsonValue parse_object(std::size_t depth) {
    expect('{');
    JsonValue value;
    value.kind = JsonKind::Object;
    skip_space();
    if (consume('}')) return value;
    for (;;) {
      if (value.object.size() >= kMaxObjectFields) {
        throw ProtocolError("JSON object exceeds the permitted bound");
      }
      if (position_ >= input_.size() || input_[position_] != '"') {
        throw ProtocolError("JSON object key is not a string");
      }
      auto key = parse_string();
      if (value.object.find(key) != value.object.end()) {
        throw ProtocolError("duplicate JSON object key");
      }
      skip_space();
      expect(':');
      auto child = parse_value(depth + 1);
      value.object.emplace(std::move(key), std::move(child));
      skip_space();
      if (consume('}')) return value;
      expect(',');
      skip_space();
    }
  }

  std::string_view input_;
  std::size_t position_ = 0;
  std::size_t nodes_ = 0;
};

inline const JsonValue& field(const JsonValue& object, std::string_view name) {
  if (object.kind != JsonKind::Object) throw ProtocolError("protocol message must be an object");
  const auto found = object.object.find(name);
  if (found == object.object.end()) throw ProtocolError("required protocol field is missing");
  return found->second;
}

inline void exact_fields(const JsonValue& object,
                         std::initializer_list<std::string_view> names) {
  if (object.kind != JsonKind::Object || object.object.size() != names.size()) {
    throw ProtocolError("protocol object has missing or unknown fields");
  }
  for (const auto name : names) (void)field(object, name);
}

inline void exact_fields_with_optional(
    const JsonValue& object, std::initializer_list<std::string_view> required,
    std::initializer_list<std::string_view> optional) {
  if (object.kind != JsonKind::Object ||
      object.object.size() < required.size() ||
      object.object.size() > required.size() + optional.size()) {
    throw ProtocolError("protocol object has missing or unknown fields");
  }
  for (const auto name : required) (void)field(object, name);
  for (const auto& [name, value] : object.object) {
    (void)value;
    const auto required_match = std::find(required.begin(), required.end(), name);
    const auto optional_match = std::find(optional.begin(), optional.end(), name);
    if (required_match == required.end() && optional_match == optional.end()) {
      throw ProtocolError("protocol object has missing or unknown fields");
    }
  }
}

inline const JsonValue* optional_field(const JsonValue& object,
                                       std::string_view name) {
  if (object.kind != JsonKind::Object) {
    throw ProtocolError("protocol message must be an object");
  }
  const auto found = object.object.find(name);
  return found == object.object.end() ? nullptr : &found->second;
}

inline std::string string_value(const JsonValue& value) {
  if (value.kind != JsonKind::String) throw ProtocolError("protocol field must be a string");
  return value.scalar;
}

inline std::uint64_t unsigned_value(const JsonValue& value, std::uint64_t maximum) {
  if (value.kind != JsonKind::Number || value.scalar.empty() || value.scalar[0] == '-') {
    throw ProtocolError("protocol field must be an unsigned integer");
  }
  std::uint64_t result = 0;
  const auto parsed = std::from_chars(value.scalar.data(),
                                      value.scalar.data() + value.scalar.size(), result);
  if (parsed.ec != std::errc{} || parsed.ptr != value.scalar.data() + value.scalar.size() ||
      result > maximum) {
    throw ProtocolError("protocol integer is outside its permitted range");
  }
  return result;
}

inline std::string bounded_text(const JsonValue& value, std::size_t maximum,
                                bool printable_ascii = false) {
  auto result = string_value(value);
  if (result.empty() || result.size() > maximum || !valid_utf8(result)) {
    throw ProtocolError("protocol text field is outside its permitted bound");
  }
  for (const unsigned char c : result) {
    if (c < 0x20 || c == 0x7f || (printable_ascii && c >= 0x80)) {
      throw ProtocolError("protocol text field contains a disallowed character");
    }
  }
  return result;
}

inline std::uint32_t protocol_version(const JsonValue& object) {
  const auto version = unsigned_value(field(object, "protocol_version"),
                                      std::numeric_limits<std::uint32_t>::max());
  if (version != kProtocolVersion) throw ProtocolError("unsupported IPC protocol version");
  return static_cast<std::uint32_t>(version);
}

inline std::string message_type(const JsonValue& object) {
  return string_value(field(object, "type"));
}

template <std::size_t Size>
inline std::array<std::uint8_t, Size> decode_hex(const JsonValue& value) {
  const auto text = string_value(value);
  if (text.size() != Size * 2) throw ProtocolError("hex field has an invalid length");
  std::array<std::uint8_t, Size> result{};
  const auto digit = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  for (std::size_t i = 0; i < Size; ++i) {
    const auto high = digit(text[i * 2]);
    const auto low = digit(text[i * 2 + 1]);
    if (high < 0 || low < 0) throw ProtocolError("hex field contains a non-hex digit");
    result[i] = static_cast<std::uint8_t>((high << 4) | low);
  }
  return result;
}

template <std::size_t Size>
inline std::string encode_hex(const std::array<std::uint8_t, Size>& bytes) {
  constexpr char digits[] = "0123456789abcdef";
  std::string result(Size * 2, '0');
  for (std::size_t i = 0; i < Size; ++i) {
    result[i * 2] = digits[bytes[i] >> 4];
    result[i * 2 + 1] = digits[bytes[i] & 0x0f];
  }
  return result;
}

inline std::string quote_json(std::string_view text) {
  static constexpr char hex[] = "0123456789abcdef";
  std::string result;
  result.reserve(text.size() + 2);
  result.push_back('"');
  for (const unsigned char c : text) {
    switch (c) {
      case '"': result += "\\\""; break;
      case '\\': result += "\\\\"; break;
      case '\b': result += "\\b"; break;
      case '\f': result += "\\f"; break;
      case '\n': result += "\\n"; break;
      case '\r': result += "\\r"; break;
      case '\t': result += "\\t"; break;
      default:
        if (c < 0x20) {
          result += "\\u00";
          result.push_back(hex[c >> 4]);
          result.push_back(hex[c & 0x0f]);
        } else {
          result.push_back(static_cast<char>(c));
        }
    }
  }
  result.push_back('"');
  return result;
}

inline std::string decimal(std::uint64_t value) {
  std::array<char, 32> buffer{};
  const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
  if (result.ec != std::errc{}) throw ProtocolError("could not format protocol integer");
  return std::string(buffer.data(), result.ptr);
}

}  // namespace protocol_detail

class ImmutableWorkSnapshot final {
 public:
  ImmutableWorkSnapshot(std::string job_id, std::uint64_t connection_generation,
                        std::uint64_t job_generation,
                        std::array<std::uint8_t, 80> header,
                        std::array<std::uint8_t, 32> target,
                        std::uint32_t nonce_start, std::uint64_t nonce_count)
      : job_id_(std::move(job_id)),
        connection_generation_(connection_generation),
        job_generation_(job_generation),
        header_(header),
        target_(target),
        nonce_start_(nonce_start),
        nonce_count_(nonce_count) {
    protocol_detail::validate_job_id(job_id_);
    if (nonce_count_ == 0 || nonce_count_ > kNonceSpace - nonce_start_) {
      throw ProtocolError("nonce range is empty or wraps the 32-bit nonce space");
    }
  }

  const std::string& job_id() const noexcept { return job_id_; }
  std::uint64_t connection_generation() const noexcept { return connection_generation_; }
  std::uint64_t job_generation() const noexcept { return job_generation_; }
  const std::array<std::uint8_t, 80>& header() const noexcept { return header_; }
  const std::array<std::uint8_t, 32>& target() const noexcept { return target_; }
  std::uint32_t nonce_start() const noexcept { return nonce_start_; }
  std::uint64_t nonce_count() const noexcept { return nonce_count_; }

 private:
  std::string job_id_;
  std::uint64_t connection_generation_;
  std::uint64_t job_generation_;
  std::array<std::uint8_t, 80> header_;
  std::array<std::uint8_t, 32> target_;
  std::uint32_t nonce_start_;
  std::uint64_t nonce_count_;
};

class SearchRequest final {
 public:
  SearchRequest(std::string engine_instance_id, std::uint64_t request_id,
                ImmutableWorkSnapshot work)
      : engine_instance_id_(std::move(engine_instance_id)),
        request_id_(request_id),
        work_(std::move(work)) {
    if (request_id_ == 0) {
      throw ProtocolError("engine identity or request ID is invalid");
    }
    protocol_detail::validate_engine_id(engine_instance_id_);
  }

  const std::string& engine_instance_id() const noexcept { return engine_instance_id_; }
  std::uint64_t request_id() const noexcept { return request_id_; }
  const ImmutableWorkSnapshot& work() const noexcept { return work_; }

 private:
  std::string engine_instance_id_;
  std::uint64_t request_id_;
  ImmutableWorkSnapshot work_;
};

struct CancelRequest final {
  std::string engine_instance_id;
  std::uint64_t request_id = 0;
};

struct ShutdownRequest final {
  std::string engine_instance_id;
};

using ClientMessage = std::variant<SearchRequest, CancelRequest, ShutdownRequest>;

enum class TerminalStatus { Complete, Cancelled, Error };
enum class EngineErrorCode {
  InvalidRequest,
  UnsupportedVersion,
  Busy,
  NonceRange,
  CudaRuntime,
  DeviceLost,
  DeadlineExceeded,
  Internal,
  ProtocolFailure,
  InvalidCancel,
  UnknownOperation,
};

struct Candidate final {
  std::uint32_t nonce = 0;
  std::array<std::uint8_t, 32> digest{};
};

struct SearchResponse final {
  std::string engine_instance_id;
  std::uint64_t request_id = 0;
  std::uint64_t connection_generation = 0;
  std::uint64_t job_generation = 0;
  std::string job_id;
  TerminalStatus status = TerminalStatus::Error;
  std::uint64_t processed_nonce_count = 0;
  std::vector<Candidate> candidates;
  std::optional<EngineErrorCode> error_code;
  std::optional<PersistentCudaRequestTimings> persistent_timings;
};

struct ReadyMessage final {
  std::optional<PersistentCudaStartupTimings> persistent_startup_timings;
};
struct CancelAck final {
  std::string engine_instance_id;
  std::uint64_t request_id = 0;
};
struct ShutdownAck final {
  std::string engine_instance_id;
  std::optional<PersistentCudaTeardownTimings> persistent_teardown_timings = std::nullopt;
};
struct ProtocolErrorMessage final {
  std::string engine_instance_id;
  std::uint64_t request_id = 0;
  EngineErrorCode error_code = EngineErrorCode::Internal;
};
using EngineMessage = std::variant<ReadyMessage, SearchResponse, CancelAck,
                                   ShutdownAck, ProtocolErrorMessage>;

namespace protocol_detail {

inline const char* error_code_name(EngineErrorCode code) {
  switch (code) {
    case EngineErrorCode::InvalidRequest: return "invalid_request";
    case EngineErrorCode::UnsupportedVersion: return "unsupported_version";
    case EngineErrorCode::Busy: return "busy";
    case EngineErrorCode::NonceRange: return "nonce_range";
    case EngineErrorCode::CudaRuntime: return "cuda_runtime";
    case EngineErrorCode::DeviceLost: return "device_lost";
    case EngineErrorCode::DeadlineExceeded: return "deadline_exceeded";
    case EngineErrorCode::Internal: return "internal";
    case EngineErrorCode::ProtocolFailure: return "protocol_failure";
    case EngineErrorCode::InvalidCancel: return "invalid_cancel";
    case EngineErrorCode::UnknownOperation: return "unknown_operation";
  }
  throw ProtocolError("unknown engine error code");
}

inline EngineErrorCode parse_error_code(const JsonValue& value) {
  const auto code = string_value(value);
  if (code == "invalid_request") return EngineErrorCode::InvalidRequest;
  if (code == "unsupported_version") return EngineErrorCode::UnsupportedVersion;
  if (code == "busy") return EngineErrorCode::Busy;
  if (code == "nonce_range") return EngineErrorCode::NonceRange;
  if (code == "cuda_runtime") return EngineErrorCode::CudaRuntime;
  if (code == "device_lost") return EngineErrorCode::DeviceLost;
  if (code == "deadline_exceeded") return EngineErrorCode::DeadlineExceeded;
  if (code == "internal") return EngineErrorCode::Internal;
  if (code == "protocol_failure") return EngineErrorCode::ProtocolFailure;
  if (code == "invalid_cancel") return EngineErrorCode::InvalidCancel;
  if (code == "unknown_operation") return EngineErrorCode::UnknownOperation;
  throw ProtocolError("unknown engine error code");
}

inline std::uint64_t u64_field(const JsonValue& object, std::string_view name) {
  return unsigned_value(field(object, name), std::numeric_limits<std::uint64_t>::max());
}

inline std::uint32_t u32_field(const JsonValue& object, std::string_view name) {
  return static_cast<std::uint32_t>(unsigned_value(
      field(object, name), std::numeric_limits<std::uint32_t>::max()));
}

inline bool boolean_value(const JsonValue& value) {
  if (value.kind != JsonKind::Boolean) {
    throw ProtocolError("protocol field must be a boolean");
  }
  return value.boolean;
}

inline PersistentCudaStartupTimings parse_persistent_startup_timings(
    const JsonValue& value) {
  exact_fields(value, {"device_discovery_wall_us", "context_init_wall_us",
                       "device_buffer_allocation_wall_us", "event_creation_wall_us"});
  return PersistentCudaStartupTimings{
      unsigned_value(field(value, "device_discovery_wall_us"),
                     std::numeric_limits<std::uint64_t>::max()),
      unsigned_value(field(value, "context_init_wall_us"),
                     std::numeric_limits<std::uint64_t>::max()),
      unsigned_value(field(value, "device_buffer_allocation_wall_us"),
                     std::numeric_limits<std::uint64_t>::max()),
      unsigned_value(field(value, "event_creation_wall_us"),
                     std::numeric_limits<std::uint64_t>::max())};
}

inline PersistentCudaRequestTimings parse_persistent_request_timings(
    const JsonValue& value) {
  exact_fields(value, {"matrix_cache_hit", "job_prepare_wall_us",
                       "matrix_prepare_cuda_event_us", "gpu_kernel_cuda_event_us",
                       "host_to_device_wall_us", "device_to_host_wall_us",
                       "helper_cpu_candidate_recheck_wall_us",
                       "helper_verified_candidate_count"});
  return PersistentCudaRequestTimings{
      boolean_value(field(value, "matrix_cache_hit")),
      unsigned_value(field(value, "job_prepare_wall_us"),
                     std::numeric_limits<std::uint64_t>::max()),
      unsigned_value(field(value, "matrix_prepare_cuda_event_us"),
                     std::numeric_limits<std::uint64_t>::max()),
      unsigned_value(field(value, "gpu_kernel_cuda_event_us"),
                     std::numeric_limits<std::uint64_t>::max()),
      unsigned_value(field(value, "host_to_device_wall_us"),
                     std::numeric_limits<std::uint64_t>::max()),
      unsigned_value(field(value, "device_to_host_wall_us"),
                     std::numeric_limits<std::uint64_t>::max()),
      unsigned_value(field(value, "helper_cpu_candidate_recheck_wall_us"),
                     std::numeric_limits<std::uint64_t>::max()),
      unsigned_value(field(value, "helper_verified_candidate_count"),
                     kMaxArrayItems)};
}

inline PersistentCudaTeardownTimings parse_persistent_teardown_timings(
    const JsonValue& value) {
  exact_fields(value, {"device_buffer_cleanup_wall_us",
                       "cuda_event_cleanup_wall_us"});
  return PersistentCudaTeardownTimings{
      unsigned_value(field(value, "device_buffer_cleanup_wall_us"),
                     std::numeric_limits<std::uint64_t>::max()),
      unsigned_value(field(value, "cuda_event_cleanup_wall_us"),
                     std::numeric_limits<std::uint64_t>::max())};
}

inline std::string encode_persistent_startup_timings(
    const PersistentCudaStartupTimings& timings) {
  return "{\"device_discovery_wall_us\":" +
      decimal(timings.device_discovery_wall_us) +
      ",\"context_init_wall_us\":" + decimal(timings.context_init_wall_us) +
      ",\"device_buffer_allocation_wall_us\":" +
      decimal(timings.device_buffer_allocation_wall_us) +
      ",\"event_creation_wall_us\":" + decimal(timings.event_creation_wall_us) + "}";
}

inline std::string encode_persistent_request_timings(
    const PersistentCudaRequestTimings& timings) {
  return "{\"matrix_cache_hit\":" +
      std::string(timings.matrix_cache_hit ? "true" : "false") +
      ",\"job_prepare_wall_us\":" + decimal(timings.job_prepare_wall_us) +
      ",\"matrix_prepare_cuda_event_us\":" + decimal(timings.matrix_prepare_cuda_event_us) +
      ",\"gpu_kernel_cuda_event_us\":" + decimal(timings.gpu_kernel_cuda_event_us) +
      ",\"host_to_device_wall_us\":" + decimal(timings.host_to_device_wall_us) +
      ",\"device_to_host_wall_us\":" + decimal(timings.device_to_host_wall_us) +
      ",\"helper_cpu_candidate_recheck_wall_us\":" +
      decimal(timings.helper_cpu_candidate_recheck_wall_us) +
      ",\"helper_verified_candidate_count\":" +
      decimal(timings.helper_verified_candidate_count) + "}";
}

inline std::string engine_id_field(const JsonValue& object) {
  return bounded_text(field(object, "engine_instance_id"),
                      kMaxEngineInstanceIdBytes, true);
}

}  // namespace protocol_detail

inline ClientMessage parse_client_message(std::string_view body) {
  using namespace protocol_detail;
  const auto root = JsonParser(body).parse();
  if (root.kind != JsonKind::Object) throw ProtocolError("protocol message must be an object");
  (void)protocol_version(root);
  const auto type = message_type(root);
  if (type == "search") {
    exact_fields(root, {"protocol_version", "type", "engine_instance_id", "request_id",
                        "connection_generation", "job_generation", "job_id",
                        "header80_hex", "target32_hex", "nonce_start", "nonce_count"});
    auto engine = engine_id_field(root);
    const auto request_id = u64_field(root, "request_id");
    auto job = bounded_text(field(root, "job_id"), kMaxJobIdBytes);
    const auto connection = u64_field(root, "connection_generation");
    const auto generation = u64_field(root, "job_generation");
    auto header = decode_hex<80>(field(root, "header80_hex"));
    auto target = decode_hex<32>(field(root, "target32_hex"));
    const auto start = u32_field(root, "nonce_start");
    const auto count = unsigned_value(field(root, "nonce_count"), kNonceSpace);
    ImmutableWorkSnapshot work(std::move(job), connection, generation, header, target,
                               start, count);
    return SearchRequest(std::move(engine), request_id, std::move(work));
  }
  if (type == "cancel") {
    exact_fields(root, {"protocol_version", "type", "engine_instance_id", "request_id"});
    auto engine = engine_id_field(root);
    const auto request = u64_field(root, "request_id");
    if (request == 0) throw ProtocolError("request ID must be positive");
    return CancelRequest{std::move(engine), request};
  }
  if (type == "shutdown") {
    exact_fields(root, {"protocol_version", "type", "engine_instance_id"});
    return ShutdownRequest{engine_id_field(root)};
  }
  throw ProtocolError("unknown client message type");
}

inline EngineMessage parse_engine_message(std::string_view body) {
  using namespace protocol_detail;
  const auto root = JsonParser(body).parse();
  if (root.kind != JsonKind::Object) throw ProtocolError("protocol message must be an object");
  (void)protocol_version(root);
  const auto type = message_type(root);
  if (type == "ready") {
    exact_fields_with_optional(root, {"protocol_version", "type"},
                               {"persistent_startup_timings"});
    ReadyMessage ready;
    if (const auto* timings = optional_field(root, "persistent_startup_timings")) {
      ready.persistent_startup_timings = parse_persistent_startup_timings(*timings);
    }
    return ready;
  }
  if (type == "cancel_ack") {
    exact_fields(root, {"protocol_version", "type", "engine_instance_id", "request_id"});
    auto engine = engine_id_field(root);
    const auto request = u64_field(root, "request_id");
    if (request == 0) throw ProtocolError("request ID must be positive");
    return CancelAck{std::move(engine), request};
  }
  if (type == "shutdown_ack") {
    exact_fields_with_optional(
        root, {"protocol_version", "type", "engine_instance_id"},
        {"persistent_cuda_teardown_timings"});
    ShutdownAck acknowledgement{engine_id_field(root)};
    if (const auto* timings = optional_field(root, "persistent_cuda_teardown_timings")) {
      acknowledgement.persistent_teardown_timings =
          parse_persistent_teardown_timings(*timings);
    }
    return acknowledgement;
  }
  if (type == "protocol_error") {
    exact_fields(root, {"protocol_version", "type", "engine_instance_id", "request_id", "code"});
    auto engine = engine_id_field(root);
    return ProtocolErrorMessage{std::move(engine), u64_field(root, "request_id"),
                                parse_error_code(field(root, "code"))};
  }
  if (type != "search_result") throw ProtocolError("unknown engine message type");

  const auto status_text = string_value(field(root, "status"));
  SearchResponse response;
  response.engine_instance_id = engine_id_field(root);
  response.request_id = u64_field(root, "request_id");
  response.connection_generation = u64_field(root, "connection_generation");
  response.job_generation = u64_field(root, "job_generation");
  response.job_id = bounded_text(field(root, "job_id"), kMaxJobIdBytes);
  if (response.request_id == 0) throw ProtocolError("request ID must be positive");

  if (status_text == "complete") {
    exact_fields_with_optional(
        root, {"protocol_version", "type", "engine_instance_id", "request_id",
               "connection_generation", "job_generation", "job_id", "status",
               "processed_nonce_count", "candidates"},
        {"persistent_cuda_timings"});
    response.status = TerminalStatus::Complete;
    response.processed_nonce_count = unsigned_value(
        field(root, "processed_nonce_count"), kNonceSpace);
    const auto& candidates = field(root, "candidates");
    if (candidates.kind != JsonKind::Array || candidates.array.size() > kMaxArrayItems) {
      throw ProtocolError("candidate list is invalid or oversized");
    }
    response.candidates.reserve(candidates.array.size());
    for (const auto& item : candidates.array) {
      exact_fields(item, {"nonce", "digest_hex"});
      response.candidates.push_back(Candidate{
          u32_field(item, "nonce"), decode_hex<32>(field(item, "digest_hex"))});
    }
    if (const auto* timings = optional_field(root, "persistent_cuda_timings")) {
      response.persistent_timings = parse_persistent_request_timings(*timings);
    }
    return response;
  }
  if (status_text == "cancelled") {
    exact_fields_with_optional(
        root, {"protocol_version", "type", "engine_instance_id", "request_id",
               "connection_generation", "job_generation", "job_id", "status",
               "processed_nonce_count"},
        {"persistent_cuda_timings"});
    response.status = TerminalStatus::Cancelled;
    response.processed_nonce_count = unsigned_value(
        field(root, "processed_nonce_count"), kNonceSpace);
    if (const auto* timings = optional_field(root, "persistent_cuda_timings")) {
      response.persistent_timings = parse_persistent_request_timings(*timings);
    }
    return response;
  }
  if (status_text == "error") {
    exact_fields(root, {"protocol_version", "type", "engine_instance_id", "request_id",
                        "connection_generation", "job_generation", "job_id", "status",
                        "error_code"});
    response.status = TerminalStatus::Error;
    response.error_code = parse_error_code(field(root, "error_code"));
    return response;
  }
  throw ProtocolError("unknown terminal search status");
}

inline std::string encode_search_request(const SearchRequest& request) {
  using namespace protocol_detail;
  const auto& work = request.work();
  std::string result = "{\"protocol_version\":" + decimal(kProtocolVersion) +
                       ",\"type\":\"search\",\"engine_instance_id\":";
  result += quote_json(request.engine_instance_id());
  result += ",\"request_id\":" + decimal(request.request_id());
  result += ",\"connection_generation\":" + decimal(work.connection_generation());
  result += ",\"job_generation\":" + decimal(work.job_generation());
  result += ",\"job_id\":" + quote_json(work.job_id());
  result += ",\"header80_hex\":" + quote_json(encode_hex(work.header()));
  result += ",\"target32_hex\":" + quote_json(encode_hex(work.target()));
  result += ",\"nonce_start\":" + decimal(work.nonce_start());
  result += ",\"nonce_count\":" + decimal(work.nonce_count()) + "}";
  if (result.size() > kMaxFrameBytes) throw ProtocolError("encoded search request exceeds frame limit");
  return result;
}

inline std::string encode_cancel_request(const CancelRequest& request) {
  using namespace protocol_detail;
  validate_engine_id(request.engine_instance_id);
  if (request.request_id == 0) throw ProtocolError("cancel request ID is invalid");
  std::string result = "{\"protocol_version\":" + decimal(kProtocolVersion) +
                       ",\"type\":\"cancel\",\"engine_instance_id\":";
  result += quote_json(request.engine_instance_id);
  result += ",\"request_id\":" + decimal(request.request_id) + "}";
  return result;
}

inline std::string encode_shutdown_request(const ShutdownRequest& request) {
  using namespace protocol_detail;
  validate_engine_id(request.engine_instance_id);
  return "{\"protocol_version\":" + decimal(kProtocolVersion) +
         ",\"type\":\"shutdown\",\"engine_instance_id\":" +
         quote_json(request.engine_instance_id) + "}";
}

inline std::string encode_search_response(const SearchResponse& response) {
  using namespace protocol_detail;
  validate_engine_id(response.engine_instance_id);
  validate_job_id(response.job_id);
  if (response.request_id == 0 || response.processed_nonce_count > kNonceSpace ||
      response.candidates.size() > kMaxArrayItems) {
    throw ProtocolError("search response is outside its permitted bounds");
  }
  std::string result = "{\"protocol_version\":" + decimal(kProtocolVersion) +
                       ",\"type\":\"search_result\",\"engine_instance_id\":";
  result += quote_json(response.engine_instance_id);
  result += ",\"request_id\":" + decimal(response.request_id);
  result += ",\"connection_generation\":" + decimal(response.connection_generation);
  result += ",\"job_generation\":" + decimal(response.job_generation);
  result += ",\"job_id\":" + quote_json(response.job_id);
  if (response.status == TerminalStatus::Complete) {
    if (response.error_code) {
      throw ProtocolError("complete response cannot carry an error code");
    }
    result += ",\"status\":\"complete\",\"processed_nonce_count\":" +
              decimal(response.processed_nonce_count) + ",\"candidates\":[";
    for (std::size_t i = 0; i < response.candidates.size(); ++i) {
      if (i != 0) result.push_back(',');
      result += "{\"nonce\":" + decimal(response.candidates[i].nonce) +
                ",\"digest_hex\":" + quote_json(encode_hex(response.candidates[i].digest)) + "}";
    }
    result += "]";
  } else if (response.status == TerminalStatus::Cancelled) {
    if (!response.candidates.empty() || response.error_code) {
      throw ProtocolError("cancelled response cannot carry candidates or an error code");
    }
    result += ",\"status\":\"cancelled\",\"processed_nonce_count\":" +
              decimal(response.processed_nonce_count);
  } else {
    if (!response.candidates.empty() || !response.error_code ||
        response.persistent_timings) {
      throw ProtocolError("error response requires an error code and no candidates");
    }
    result += ",\"status\":\"error\",\"error_code\":" +
              quote_json(error_code_name(*response.error_code));
  }
  if (response.persistent_timings) {
    result += ",\"persistent_cuda_timings\":" +
              encode_persistent_request_timings(*response.persistent_timings);
  }
  result.push_back('}');
  if (result.size() > kMaxFrameBytes) throw ProtocolError("encoded response exceeds frame limit");
  return result;
}

inline std::string encode_ready_message(const ReadyMessage& message) {
  using namespace protocol_detail;
  std::string result = "{\"protocol_version\":" + decimal(kProtocolVersion) +
                       ",\"type\":\"ready\"";
  if (message.persistent_startup_timings) {
    result += ",\"persistent_startup_timings\":" +
              encode_persistent_startup_timings(*message.persistent_startup_timings);
  }
  result.push_back('}');
  if (result.size() > kMaxFrameBytes) throw ProtocolError("encoded ready message exceeds frame limit");
  return result;
}

inline std::string encode_shutdown_ack(const ShutdownAck& acknowledgement) {
  using namespace protocol_detail;
  std::string result = "{\"protocol_version\":" + decimal(kProtocolVersion) +
      ",\"type\":\"shutdown_ack\",\"engine_instance_id\":" +
      quote_json(acknowledgement.engine_instance_id);
  if (acknowledgement.persistent_teardown_timings) {
    const auto& timings = *acknowledgement.persistent_teardown_timings;
    result += ",\"persistent_cuda_teardown_timings\":{\"device_buffer_cleanup_wall_us\":" +
        decimal(timings.device_buffer_cleanup_wall_us) +
        ",\"cuda_event_cleanup_wall_us\":" +
        decimal(timings.cuda_event_cleanup_wall_us) + "}";
  }
  result.push_back('}');
  if (result.size() > kMaxFrameBytes)
    throw ProtocolError("encoded shutdown acknowledgement exceeds frame limit");
  return result;
}

inline void validate_response_for_request(const SearchRequest& request,
                                          const SearchResponse& response) {
  const auto& work = request.work();
  if (response.engine_instance_id != request.engine_instance_id() ||
      response.request_id != request.request_id() ||
      response.connection_generation != work.connection_generation() ||
      response.job_generation != work.job_generation() || response.job_id != work.job_id()) {
    throw ProtocolError("terminal response correlation does not match the request");
  }
  if (response.processed_nonce_count > work.nonce_count()) {
    throw ProtocolError("terminal response processed beyond the requested nonce range");
  }
  if (response.status == TerminalStatus::Error) {
    if (!response.error_code || !response.candidates.empty()) {
      throw ProtocolError("engine error cannot be represented as an empty successful search");
    }
    return;
  }
  if (response.error_code) throw ProtocolError("non-error terminal response carries an error code");
  if (response.status == TerminalStatus::Complete &&
      response.candidates.empty() &&
      response.processed_nonce_count != work.nonce_count()) {
    throw ProtocolError("candidate-free complete response did not process the full nonce range");
  }
  if (response.status == TerminalStatus::Cancelled && !response.candidates.empty()) {
    throw ProtocolError("cancelled search response contains candidates");
  }
  const auto first = static_cast<std::uint64_t>(work.nonce_start());
  const auto processed_end = first + response.processed_nonce_count;
  if (response.candidates.size() > response.processed_nonce_count) {
    throw ProtocolError("candidate count exceeds the processed nonce count");
  }
  std::set<std::uint32_t> seen;
  for (const auto& candidate : response.candidates) {
    if (candidate.nonce < first || candidate.nonce >= processed_end ||
        !seen.insert(candidate.nonce).second) {
      throw ProtocolError("candidate nonce is outside the processed range or duplicated");
    }
  }
}

inline void validate_shutdown_ack(const ShutdownRequest& request,
                                  const ShutdownAck& response) {
  if (response.engine_instance_id != request.engine_instance_id) {
    throw ProtocolError("shutdown acknowledgement engine identity mismatch");
  }
}

enum class CompletionKind { ReadyForCpuRecheck, StaleDiscarded, Cancelled, CancelledResultDiscarded, EngineError };
struct InFlightCompletion final {
  CompletionKind kind = CompletionKind::EngineError;
  std::uint64_t processed_nonce_count = 0;
  std::vector<Candidate> candidates;
  std::optional<EngineErrorCode> error_code;
  std::optional<PersistentCudaRequestTimings> persistent_timings;
  std::optional<PersistentCudaIpcTimings> persistent_ipc_timings;
};

// Per-engine request fence. It bounds client work to one outstanding search,
// enforces monotonic request IDs, and drops candidates after cancel or a job
// generation transition. It does not perform the canonical CPU digest check.
class OneInFlightSearch final {
 public:
  explicit OneInFlightSearch(std::string engine_instance_id)
      : engine_instance_id_(std::move(engine_instance_id)) {
    protocol_detail::validate_engine_id(engine_instance_id_);
  }

  void begin(SearchRequest request) {
    if (active_) throw BackpressureError("a search request is already in flight");
    if (request.engine_instance_id() != engine_instance_id_ ||
        request.request_id() <= last_request_id_) {
      throw ProtocolError("engine identity changed or request ID is not monotonic");
    }
    last_request_id_ = request.request_id();
    active_.emplace(std::move(request));
    cancellation_requested_ = false;
    cancellation_acknowledged_ = false;
  }

  CancelRequest request_cancel() {
    if (!active_) throw ProtocolError("no search request is active");
    if (cancellation_requested_) throw BackpressureError("cancellation is already in flight");
    cancellation_requested_ = true;
    return CancelRequest{engine_instance_id_, active_->request_id()};
  }

  // A matching late cancel acknowledgement after a terminal result is benign
  // and is ignored; other out-of-order acknowledgements are protocol errors.
  bool accept_cancel_ack(const CancelAck& ack) {
    if (ack.engine_instance_id != engine_instance_id_) {
      throw ProtocolError("cancel acknowledgement engine identity mismatch");
    }
    if (last_terminal_had_cancel_ && ack.request_id == last_terminal_request_id_) return false;
    if (!active_) {
      throw ProtocolError("cancel acknowledgement has no matching request");
    }
    if (ack.request_id != active_->request_id() || !cancellation_requested_) {
      throw ProtocolError("cancel acknowledgement request mismatch");
    }
    if (cancellation_acknowledged_) return false;
    cancellation_acknowledged_ = true;
    return true;
  }

  InFlightCompletion finish(SearchResponse response,
                            std::uint64_t current_connection_generation,
                            std::uint64_t current_job_generation) {
    if (!active_) throw ProtocolError("terminal response has no in-flight request");
    validate_response_for_request(*active_, response);
    InFlightCompletion completion;
    completion.processed_nonce_count = response.processed_nonce_count;
    completion.persistent_timings = response.persistent_timings;
    if (response.status == TerminalStatus::Error) {
      completion.kind = CompletionKind::EngineError;
      completion.error_code = response.error_code;
    } else if (cancellation_requested_) {
      completion.kind = CompletionKind::CancelledResultDiscarded;
    } else if (active_->work().connection_generation() != current_connection_generation ||
               active_->work().job_generation() != current_job_generation) {
      completion.kind = CompletionKind::StaleDiscarded;
    } else if (response.status == TerminalStatus::Cancelled) {
      completion.kind = CompletionKind::Cancelled;
    } else {
      completion.kind = CompletionKind::ReadyForCpuRecheck;
      completion.candidates = std::move(response.candidates);
    }
    last_terminal_request_id_ = active_->request_id();
    last_terminal_had_cancel_ = cancellation_requested_;
    active_.reset();
    cancellation_requested_ = false;
    cancellation_acknowledged_ = false;
    return completion;
  }

  InFlightCompletion fail(ProtocolErrorMessage message) {
    if (!active_) throw ProtocolError("protocol error has no in-flight request");
    if (message.engine_instance_id != engine_instance_id_ ||
        message.request_id != active_->request_id()) {
      throw ProtocolError("protocol error correlation does not match the request");
    }
    InFlightCompletion completion;
    completion.kind = CompletionKind::EngineError;
    completion.error_code = message.error_code;
    last_terminal_request_id_ = active_->request_id();
    last_terminal_had_cancel_ = cancellation_requested_;
    active_.reset();
    cancellation_requested_ = false;
    cancellation_acknowledged_ = false;
    return completion;
  }

  bool has_in_flight_request() const noexcept { return active_.has_value(); }
  bool cancellation_acknowledged() const noexcept { return cancellation_acknowledged_; }
  const SearchRequest* active_request() const noexcept {
    return active_ ? &*active_ : nullptr;
  }

 private:
  std::string engine_instance_id_;
  std::uint64_t last_request_id_ = 0;
  std::uint64_t last_terminal_request_id_ = 0;
  bool last_terminal_had_cancel_ = false;
  std::optional<SearchRequest> active_;
  bool cancellation_requested_ = false;
  bool cancellation_acknowledged_ = false;
};

}  // namespace pepepow::cuda_engine_ipc
