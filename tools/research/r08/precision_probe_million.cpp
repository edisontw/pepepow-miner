// Research-only R08 million-corpus precision and fallback study.
// The included scalar probe is preserved under docs/research/evidence/r08.
// No production path, network, pool, or share submission is used.
#define main r08_original_precision_probe_main
#include "../../../docs/research/evidence/r08/original-packages/round1/r08_cpu_research/precision_probe.cpp"
#undef main

#include <filesystem>
#include <sstream>

namespace r08_million {

struct TemplateSpec {
  U job = 0;
  W seed = 0;
  Header header{};
  int nonce_count = 0;
  std::string category;
  std::string source;
  bool has_pinned_nonce = false;
  U pinned_nonce = 0;
};

std::vector<std::string> splitCsvLine(const std::string& line) {
  std::vector<std::string> fields;
  std::stringstream input(line);
  std::string field;
  while (std::getline(input, field, ',')) fields.push_back(field);
  if (!line.empty() && line.back() == ',') fields.emplace_back();
  return fields;
}

Header parseHeaderHex(const std::string& text) {
  if (text.size() != 160) throw std::runtime_error("header must be 80 bytes");
  Header header{};
  for (size_t i = 0; i < header.size(); ++i) {
    header[i] = static_cast<B>(std::stoul(text.substr(2 * i, 2), nullptr, 16));
  }
  return header;
}

Job fromHeader(Header header) {
  Job job(0);
  job.h = header;
  std::fill(job.h.begin() + 76, job.h.end(), 0);
  const auto digest = blake(job.h.data(), job.h.size());
  W a = getle(digest.data());
  W b = getle(digest.data() + 8);
  W c = getle(digest.data() + 16);
  W e = getle(digest.data() + 24);
  for (int i = 0; i < 4096; ++i) {
    const W random_value = std::rotl(a + e, 23) + a;
    const W transition = b << 17;
    c ^= a;
    e ^= b;
    b ^= c;
    a ^= e;
    c ^= transition;
    e = std::rotl(e, 45);
    job.m[i] = static_cast<double>(U(random_value)) /
               static_cast<double>(UINT32_MAX) * 1e6;
    job.coef[i] = job.m[i] * 0.0001;
  }
  return job;
}

std::vector<TemplateSpec> readTemplates(const std::filesystem::path& path) {
  std::ifstream input(path);
  if (!input) throw std::runtime_error("cannot open corpus template CSV");
  std::string line;
  if (!std::getline(input, line)) throw std::runtime_error("empty corpus CSV");
  const std::vector<std::string> expected = {
      "job", "seed", "header_nonce_zero", "nonce_count",
      "category", "source", "pinned_nonce"};
  if (splitCsvLine(line) != expected) {
    throw std::runtime_error("unexpected corpus CSV header");
  }
  std::vector<TemplateSpec> templates;
  while (std::getline(input, line)) {
    if (line.empty()) continue;
    const auto fields = splitCsvLine(line);
    if (fields.size() != expected.size()) {
      throw std::runtime_error("invalid corpus CSV row");
    }
    TemplateSpec item;
    item.job = static_cast<U>(std::stoul(fields[0]));
    item.seed = std::stoull(fields[1]);
    item.header = parseHeaderHex(fields[2]);
    item.nonce_count = std::stoi(fields[3]);
    item.category = fields[4];
    item.source = fields[5];
    if (!fields[6].empty()) {
      const unsigned long long value = std::stoull(fields[6]);
      if (value > UINT32_MAX) throw std::runtime_error("pinned nonce out of range");
      item.has_pinned_nonce = true;
      item.pinned_nonce = static_cast<U>(value);
    }
    templates.push_back(std::move(item));
  }
  return templates;
}

std::vector<U> nonceSchedule(const TemplateSpec& item) {
  if (item.nonce_count < 258) throw std::runtime_error("nonce count too small");
  std::vector<U> nonces;
  nonces.reserve(item.nonce_count);
  for (int nonce = 0; nonce < item.nonce_count - 2; ++nonce) {
    nonces.push_back(static_cast<U>(nonce));
  }
  nonces.push_back(UINT32_MAX - 1U);
  nonces.push_back(UINT32_MAX);
  if (item.has_pinned_nonce &&
      std::find(nonces.begin(), nonces.end(), item.pinned_nonce) == nonces.end()) {
    nonces[item.nonce_count - 3] = item.pinned_nonce;
  }
  if (nonces.size() != static_cast<size_t>(item.nonce_count)) {
    throw std::runtime_error("bad nonce schedule size");
  }
  return nonces;
}

bool classifyInterval(W q, W error, W mask, W limit, bool& branch) {
  if (error > q || error > mask - q) return false;
  if (q + error <= limit) {
    branch = true;
    return true;
  }
  if (q - error > limit) {
    branch = false;
    return true;
  }
  return false;
}

template <int F>
using SimpleTable = std::array<W, 4096 * 16>;

template <int F>
SimpleTable<F> makeSimpleTable(const Job& job) {
  SimpleTable<F> values{};
  for (int i = 0; i < 4096; ++i) {
    for (int vector_value = 0; vector_value < 16; ++vector_value) {
      values[i * 16 + vector_value] =
          quant(job.coef[i] * static_cast<double>(vector_value), F, true);
    }
  }
  return values;
}

struct Certificate {
  Hash digest{};
  Hash mixed{};
  int reason = 0;  // 1 branch interval, 2 row integer, 3 range
  int cell = -1;
};

template <int F>
Certificate wholeNonceCertificate(const Job& job, const Input& input,
                                  const SimpleTable<F>& table) {
  constexpr W mask = (W(1024) << F) - 1;
  constexpr W scale = W(1) << F;
  const W limit = static_cast<W>(std::ldexp(0.02, F + 10));
  W selector = 0;
  W selector_error = 0;
  W previous = 0;
  Hash mixed{};
  bool complex_branch = true;
  for (int row = 0; row < 64; ++row) {
    W sum = 0;
    W error = 0;
    for (int column = 0; column < 64; ++column) {
      const int cell = row * 64 + column;
      if (!classifyInterval(selector, selector_error, mask, limit,
                            complex_branch)) {
        return {{}, {}, 1, cell};
      }
      const B vector_value = input.v[column];
      W increment = 0;
      if (vector_value != 0) {
        if (complex_branch) {
          const double value = nonlinear(
              job.m[cell] * static_cast<double>(input.x) *
                  static_cast<double>(vector_value) +
                  static_cast<double>(input.nonce & 255U),
              nullptr) *
              static_cast<double>(vector_value) * 1234.0;
          if (!(value >= 0.0 && value < 80000.0)) return {{}, {}, 3, cell};
          increment = quant(value, F, true);
        } else {
          increment = table[cell * 16 + vector_value];
        }
        ++error;
      }
      sum = (sum + increment) & mask;
      selector = sum;
      selector_error = error;
    }
    const W fraction = sum & (scale - 1);
    if (error > fraction || error >= scale - fraction) {
      return {{}, {}, 2, row * 64 + 63};
    }
    const W integer = sum >> F;
    if ((row & 1) == 0) {
      previous = integer;
    } else {
      mixed[row / 2] = B((previous + integer) & 255U) ^ input.h[row / 2];
    }
  }
  Certificate result;
  result.mixed = mixed;
  result.digest = blake(mixed.data(), mixed.size());
  std::reverse(result.digest.begin(), result.digest.end());
  return result;
}

struct StrictRow {
  W integer = 0;
  double selector = 0.0;
  std::array<B, 64> branches{};
  std::array<double, 64> terms{};
};

StrictRow strictRow(const Job& job, const Input& input, int row,
                    double selector) {
  StrictRow result;
  double sum = 0.0;
  for (int column = 0; column < 64; ++column) {
    const int cell = row * 64 + column;
    const B vector_value = input.v[column];
    const bool complex_branch = selector <= 0.02;
    result.branches[column] = static_cast<B>(complex_branch);
    double term = 0.0;
    if (complex_branch) {
      term = nonlinear(job.m[cell] * static_cast<double>(input.x) *
                           static_cast<double>(vector_value) +
                           static_cast<double>(input.nonce & 255U),
                       nullptr) *
             static_cast<double>(vector_value) * 1234.0;
    } else {
      term = job.m[cell] * 0.0001 * static_cast<double>(vector_value);
    }
    result.terms[column] = term;
    sum += term;
    selector = residue(sum);
  }
  result.integer = static_cast<W>(sum);
  result.selector = selector;
  return result;
}

struct RowLocalMetrics {
  W row_fallbacks = 0;
  W branch_fallbacks = 0;
  W integer_fallbacks = 0;
  W range_fallbacks = 0;
  W strict_prefix_rows_replayed = 0;
};

template <int F>
Result rowLocalCertificate(const Job& job, const Input& input,
                           const SimpleTable<F>& table,
                           RowLocalMetrics& metrics) {
  constexpr W mask = (W(1024) << F) - 1;
  constexpr W scale = W(1) << F;
  const W limit = static_cast<W>(std::ldexp(0.02, F + 10));
  Result output;
  W selector = 0;
  W selector_error = 0;
  W previous = 0;
  int strict_checkpoint_row = 0;
  double strict_checkpoint_selector = 0.0;

  for (int row = 0; row < 64; ++row) {
    W sum = 0;
    W error = 0;
    int reason = 0;
    for (int column = 0; column < 64; ++column) {
      const int cell = row * 64 + column;
      bool complex_branch = false;
      if (!classifyInterval(selector, selector_error, mask, limit,
                            complex_branch)) {
        reason = 1;
        break;
      }
      const B vector_value = input.v[column];
      output.branch[cell] = static_cast<B>(complex_branch);
      W increment = 0;
      double term = 0.0;
      if (complex_branch) {
        if (vector_value != 0) {
          term = nonlinear(
                     job.m[cell] * static_cast<double>(input.x) *
                         static_cast<double>(vector_value) +
                         static_cast<double>(input.nonce & 255U),
                     nullptr) *
                 static_cast<double>(vector_value) * 1234.0;
          if (!(term >= 0.0 && term < 80000.0)) {
            reason = 3;
            break;
          }
          increment = quant(term, F, true);
          ++error;
        }
      } else {
        term = job.coef[cell] * static_cast<double>(vector_value);
        if (vector_value != 0) {
          increment = table[cell * 16 + vector_value];
          ++error;
        }
      }
      output.term[cell] = term;
      sum = (sum + increment) & mask;
      selector = sum;
      selector_error = error;
    }

    if (reason == 0) {
      const W fraction = sum & (scale - 1);
      if (error > fraction || error >= scale - fraction) reason = 2;
    }

    W integer = 0;
    if (reason == 0) {
      integer = sum >> F;
    } else {
      if (reason == 1) ++metrics.branch_fallbacks;
      else if (reason == 2) ++metrics.integer_fallbacks;
      else ++metrics.range_fallbacks;

      double exact_selector = strict_checkpoint_selector;
      for (int replay = strict_checkpoint_row; replay < row; ++replay) {
        exact_selector = strictRow(job, input, replay, exact_selector).selector;
        ++metrics.strict_prefix_rows_replayed;
      }
      const StrictRow exact = strictRow(job, input, row, exact_selector);
      ++metrics.row_fallbacks;
      integer = exact.integer;
      for (int column = 0; column < 64; ++column) {
        const int cell = row * 64 + column;
        output.branch[cell] = exact.branches[column];
        output.term[cell] = exact.terms[column];
      }
      selector = quant(exact.selector, F + 10, true) & mask;
      selector_error = 1;
      strict_checkpoint_selector = exact.selector;
      strict_checkpoint_row = row + 1;
    }

    output.row[row] = static_cast<double>(integer);
    if ((row & 1) == 0) {
      previous = integer;
    } else {
      output.mixed[row / 2] = B((previous + integer) & 255U) ^ input.h[row / 2];
    }
  }
  output.digest = blake(output.mixed.data(), output.mixed.size());
  std::reverse(output.digest.begin(), output.digest.end());
  return output;
}

template <int F>
void testCertificateEdges(std::ofstream& output) {
  constexpr W mask = (W(1024) << F) - 1;
  const W limit = static_cast<W>(std::ldexp(0.02, F + 10));
  const std::array<W, 7> points = {
      0, 1, limit > 0 ? limit - 1 : 0, limit, limit + 1, mask - 1, mask};
  const std::array<W, 3> errors = {0, 1, 2};
  for (const W point : points) {
    for (const W error : errors) {
      bool branch = false;
      const bool certain = classifyInterval(point, error, mask, limit, branch);
      if (certain) {
        if (error > point || error > mask - point) {
          throw std::runtime_error("certificate crossed modular wrap");
        }
        const double low = std::ldexp(static_cast<double>(point - error), -F - 10);
        const double high = std::ldexp(static_cast<double>(point + error), -F - 10);
        if ((low <= 0.02) != (high <= 0.02) ||
            branch != (low <= 0.02)) {
          throw std::runtime_error("certificate was not conservative");
        }
      }
      output << "q" << F << ',' << point << ',' << error << ','
             << certain << ',' << branch << '\n';
    }
  }
}

void testRoundingEdges(std::ofstream& output) {
  if (quant(0.5, 0, true) != 0 || quant(1.5, 0, true) != 2 ||
      quant(2.5, 0, true) != 2 || quant(1.5, 0, false) != 1) {
    throw std::runtime_error("round-to-even edge test failed");
  }
  const double below = std::nextafter(5.0, 0.0);
  const double above = std::nextafter(5.0, INFINITY);
  if (W(below) != 4 || W(5.0) != 5 || W(above) != 5) {
    throw std::runtime_error("integer truncation edge test failed");
  }
  output << "rounding,0.5,0,RNE,0\n"
         << "rounding,1.5,0,RNE,2\n"
         << "rounding,2.5,0,RNE,2\n"
         << "rounding,1.5,0,trunc,1\n"
         << std::setprecision(17)
         << "truncation," << below << ",0,FP64," << W(below) << '\n'
         << "truncation,5,0,FP64,5\n"
         << "truncation," << above << ",0,FP64," << W(above) << '\n';
}

struct AdaptiveMetrics {
  W n = 0;
  W equal = 0;
  W q22_used = 0;
  W q28_used = 0;
  W fp64_fallback = 0;
  W q22_branch_uncertain = 0;
  W q22_integer_uncertain = 0;
  W q22_range_uncertain = 0;
  W q28_branch_uncertain = 0;
  W q28_integer_uncertain = 0;
  W q28_range_uncertain = 0;
};

void writeMismatch(std::ofstream& output, const char* variant, U job,
                   U nonce, const Header& header, const Result& reference,
                   const Hash& candidate, const Hash* candidate_mixed,
                   const Result* candidate_result) {
  if (reference.digest == candidate) return;
  int branch_differences = 0;
  int first_branch_difference = -1;
  int mixed_byte_differences = 0;
  for (int cell = 0; cell < 4096; ++cell) {
    if (candidate_result &&
        reference.branch[cell] != candidate_result->branch[cell]) {
      ++branch_differences;
      if (first_branch_difference < 0) first_branch_difference = cell;
    }
  }
  if (candidate_mixed) {
    for (int byte = 0; byte < 32; ++byte) {
      mixed_byte_differences +=
          reference.mixed[byte] != (*candidate_mixed)[byte];
    }
  }
  output << variant << ',' << job << ',' << nonce << ',' << hex(header) << ','
         << hex(reference.digest) << ',' << hex(candidate) << ','
         << (candidate_mixed ? hex(*candidate_mixed) : "") << ','
         << first_branch_difference << ',' << branch_differences << ','
         << mixed_byte_differences << '\n';
}

}  // namespace r08_million

int main(int argc, char** argv) {
  using namespace r08_million;
  try {
    selftest();
    if (std::fegetround() != FE_TONEAREST) {
      throw std::runtime_error("non-default FP rounding mode");
    }
    if (argc < 3 || argc > 4) {
      throw std::runtime_error(
          "usage: precision_probe_million <template.csv> <output-dir> [template-limit]");
    }
    const std::filesystem::path corpus_path = argv[1];
    const std::filesystem::path output_dir = argv[2];
    const size_t template_limit =
        argc == 4 ? std::stoull(argv[3]) : std::numeric_limits<size_t>::max();
    std::filesystem::create_directories(output_dir);
    const auto templates = readTemplates(corpus_path);
    if (templates.empty()) throw std::runtime_error("corpus has no templates");

    const auto strict_path = output_dir / "strict_reference_digests.csv";
    const auto mismatch_path = output_dir / "mismatches.csv";
    const auto summary_path = output_dir / "precision_summary.csv";
    const auto adaptive_path = output_dir / "adaptive_summary.csv";
    const auto branch_path = output_dir / "branch_summary.txt";
    const auto edges_path = output_dir / "numerical_edge_cases.csv";
    std::ofstream strict_digests(strict_path);
    std::ofstream mismatches(mismatch_path);
    std::ofstream summary(summary_path);
    std::ofstream adaptive_output(adaptive_path);
    std::ofstream branch_output(branch_path);
    std::ofstream edge_output(edges_path);
    if (!strict_digests || !mismatches || !summary || !adaptive_output ||
        !branch_output || !edge_output) {
      throw std::runtime_error("could not create output artifacts");
    }
    strict_digests << "job,nonce,digest\n";
    mismatches << "variant,job,nonce,header,strict_digest,candidate_digest,"
                  "candidate_mixed,first_branch_diff,branch_cell_diff,"
                  "mixed_byte_diff\n";
    summary << "variant,nonces,digest_equal,branch_cell_diff,nonce_branch_diff,"
               "mixed_byte_diff,max_term_delta_same_branch,"
               "tp4,fn4,fp4,pos4,tp8,fn8,fp8,pos8,tp12,fn12,fp12,pos12\n";
    adaptive_output << "metric,value\n";
    edge_output << "case,point,error,certified,branch\n";
    testCertificateEdges<20>(edge_output);
    testCertificateEdges<22>(edge_output);
    testCertificateEdges<24>(edge_output);
    testCertificateEdges<28>(edge_output);
    testRoundingEdges(edge_output);

    const std::vector<Config> configs = {
        {"q20-rne", Mode::Q64, 20, true},
        {"q22-mod32-rne", Mode::Mod32, 22, true},
        {"q24-rne", Mode::Q64, 24, true},
        {"q28-rne", Mode::Q64, 28, true},
    };
    std::vector<Stats> stats(configs.size() + 2);
    std::vector<std::string> names = {
        "q20-rne", "q22-mod32-rne", "q24-rne", "q28-rne",
        "row-local-q22", "row-local-q28"};
    Counts reference_counts;
    AdaptiveMetrics adaptive;
    RowLocalMetrics row22_metrics;
    RowLocalMetrics row28_metrics;
    W processed = 0;
    const auto started = std::chrono::steady_clock::now();
    const size_t limit = std::min(template_limit, templates.size());

    for (size_t template_index = 0; template_index < limit; ++template_index) {
      const TemplateSpec& item = templates[template_index];
      const Job job = fromHeader(item.header);
      const auto table22 = makeSimpleTable<22>(job);
      const auto table28 = makeSimpleTable<28>(job);
      const auto nonces = nonceSchedule(item);
      for (const U nonce : nonces) {
        const Input input(job, nonce);
        const Result reference = run(job, input, {"strict-fp64", Mode::Ref},
                                     &reference_counts);
        strict_digests << item.job << ',' << nonce << ',' << hex(reference.digest)
                       << '\n';

        std::vector<Result> candidates;
        candidates.reserve(configs.size());
        for (const Config& config : configs) {
          candidates.push_back(run(job, input, config));
        }
        for (size_t index = 0; index < configs.size(); ++index) {
          compare(stats[index], reference, candidates[index]);
          writeMismatch(mismatches, names[index].c_str(), item.job, nonce,
                        job.h, reference, candidates[index].digest,
                        &candidates[index].mixed, &candidates[index]);
        }

        const Certificate q22 = wholeNonceCertificate<22>(job, input, table22);
        Certificate q28;
        const Certificate* tier = nullptr;
        int tier_used = 0;
        if (q22.reason == 0) {
          tier = &q22;
          tier_used = 22;
          ++adaptive.q22_used;
        } else {
          adaptive.q22_branch_uncertain += q22.reason == 1;
          adaptive.q22_integer_uncertain += q22.reason == 2;
          adaptive.q22_range_uncertain += q22.reason == 3;
          q28 = wholeNonceCertificate<28>(job, input, table28);
          if (q28.reason == 0) {
            tier = &q28;
            tier_used = 28;
            ++adaptive.q28_used;
          } else {
            adaptive.q28_branch_uncertain += q28.reason == 1;
            adaptive.q28_integer_uncertain += q28.reason == 2;
            adaptive.q28_range_uncertain += q28.reason == 3;
            ++adaptive.fp64_fallback;
          }
        }
        ++adaptive.n;
        const Hash adaptive_digest =
            tier_used == 0 ? reference.digest : tier->digest;
        adaptive.equal += adaptive_digest == reference.digest;
        if (adaptive_digest != reference.digest) {
          const Hash* mixed = tier_used == 0 ? &reference.mixed : &tier->mixed;
          writeMismatch(mismatches, "tiered-q22-q28-fp64", item.job, nonce,
                        job.h, reference, adaptive_digest, mixed, nullptr);
        }

        const Result row22 =
            rowLocalCertificate<22>(job, input, table22, row22_metrics);
        const Result row28 =
            rowLocalCertificate<28>(job, input, table28, row28_metrics);
        compare(stats[4], reference, row22);
        compare(stats[5], reference, row28);
        writeMismatch(mismatches, names[4].c_str(), item.job, nonce, job.h,
                      reference, row22.digest, &row22.mixed, &row22);
        writeMismatch(mismatches, names[5].c_str(), item.job, nonce, job.h,
                      reference, row28.digest, &row28.mixed, &row28);
        ++processed;
      }
      std::cerr << "template " << item.job << " complete; nonces="
                << nonces.size() << "; category=" << item.category << '\n';
    }

    for (size_t index = 0; index < stats.size(); ++index) {
      const Stats& metric = stats[index];
      summary << names[index] << ',' << metric.n << ',' << metric.equal << ','
              << metric.branch_diff << ',' << metric.nonce_branch_diff << ','
              << metric.row_byte_diff << ','
              << std::setprecision(17) << metric.max_term_delta_same_branch;
      for (int target_index = 0; target_index < 3; ++target_index) {
        summary << ',' << metric.tp[target_index] << ',' << metric.fn[target_index]
                << ',' << metric.fp[target_index] << ','
                << metric.positives[target_index];
      }
      summary << '\n';
    }
    adaptive_output << "nonces," << adaptive.n << '\n'
                    << "digest_equal," << adaptive.equal << '\n'
                    << "q22_used," << adaptive.q22_used << '\n'
                    << "q28_used," << adaptive.q28_used << '\n'
                    << "fp64_fallback," << adaptive.fp64_fallback << '\n'
                    << "q22_branch_uncertain," << adaptive.q22_branch_uncertain << '\n'
                    << "q22_integer_uncertain," << adaptive.q22_integer_uncertain << '\n'
                    << "q22_range_uncertain," << adaptive.q22_range_uncertain << '\n'
                    << "q28_branch_uncertain," << adaptive.q28_branch_uncertain << '\n'
                    << "q28_integer_uncertain," << adaptive.q28_integer_uncertain << '\n'
                    << "q28_range_uncertain," << adaptive.q28_range_uncertain << '\n'
                    << "row_local_q22_fallbacks," << row22_metrics.row_fallbacks << '\n'
                    << "row_local_q22_branch_fallbacks," << row22_metrics.branch_fallbacks << '\n'
                    << "row_local_q22_integer_fallbacks," << row22_metrics.integer_fallbacks << '\n'
                    << "row_local_q22_range_fallbacks," << row22_metrics.range_fallbacks << '\n'
                    << "row_local_q22_prefix_rows_replayed,"
                    << row22_metrics.strict_prefix_rows_replayed << '\n'
                    << "row_local_q28_fallbacks," << row28_metrics.row_fallbacks << '\n'
                    << "row_local_q28_branch_fallbacks," << row28_metrics.branch_fallbacks << '\n'
                    << "row_local_q28_integer_fallbacks," << row28_metrics.integer_fallbacks << '\n'
                    << "row_local_q28_range_fallbacks," << row28_metrics.range_fallbacks << '\n'
                    << "row_local_q28_prefix_rows_replayed,"
                    << row28_metrics.strict_prefix_rows_replayed << '\n';

    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started)
            .count();
    branch_output << std::setprecision(17)
                  << "templates_processed=" << limit << '\n'
                  << "nonces_processed=" << processed << '\n'
                  << "cells_processed=" << processed * 4096 << '\n'
                  << "complex=" << reference_counts.complex << '\n'
                  << "zero_complex=" << reference_counts.zero_complex << '\n'
                  << "zero_simple=" << reference_counts.zero_simple << '\n'
                  << "medium=" << reference_counts.family[0] << '\n'
                  << "intermediate=" << reference_counts.family[1] << '\n'
                  << "high=" << reference_counts.family[2] << '\n'
                  << "nonfinite=" << reference_counts.nonfinite << '\n'
                  << "max_input=" << reference_counts.max_input << '\n'
                  << "max_term=" << reference_counts.max_term << '\n'
                  << "max_row=" << reference_counts.max_row << '\n'
                  << "min_branch_margin=" << reference_counts.min_branch << '\n'
                  << "min_row_margin=" << reference_counts.min_row << '\n'
                  << "wall_seconds=" << seconds << '\n';
    for (int index = 0; index < 4; ++index) {
      branch_output << "adjust_" << index << '='
                    << reference_counts.adjust[index] << '\n'
                    << "near_branch_" << levels[index] << '='
                    << reference_counts.near_branch[index] << '\n'
                    << "near_row_" << levels[index] << '='
                    << reference_counts.near_row[index] << '\n';
    }
    std::cout << "templates_processed=" << limit << "\nnonces_processed="
              << processed << "\nwall_seconds=" << std::setprecision(8)
              << seconds << "\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "error: " << error.what() << '\n';
    return 1;
  }
}
