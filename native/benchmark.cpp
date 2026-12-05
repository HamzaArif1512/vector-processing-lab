#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <immintrin.h>

#if defined(_OPENMP)
#include <omp.h>
#endif

#if !defined(__GNUC__) && !defined(__clang__)
#error "Build this benchmark with GCC or Clang."
#endif
#if !defined(__x86_64__) && !defined(__i386__)
#error "The native AVX2 benchmark requires an x86 target."
#endif

namespace {

struct Image {
  int width;
  int height;
  std::vector<std::uint8_t> rgba;
};

enum class Operation { Grayscale, Brightness };
enum class Strategy { Scalar, Avx2, OpenMp, OpenMpAvx2 };

struct Config {
  std::string input;
  std::string output = "vectorlab-native.csv";
  int threads = 4;
  int samples = 7;
  int brightness = 40;
};

std::string nextPpmToken(std::istream& input) {
  std::string token;
  while (input >> std::ws) {
    if (input.peek() != '#') break;
    std::string ignored;
    std::getline(input, ignored);
  }
  if (!(input >> token)) throw std::runtime_error("Incomplete PPM header.");
  return token;
}

Image readPpm(const std::string& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("Could not open input image: " + path);
  if (nextPpmToken(input) != "P6") {
    throw std::runtime_error("Input must be a binary PPM (P6) image.");
  }
  const int width = std::stoi(nextPpmToken(input));
  const int height = std::stoi(nextPpmToken(input));
  if (nextPpmToken(input) != "255") {
    throw std::runtime_error("PPM max channel value must be 255.");
  }
  const int separator = input.get();
  if (separator == '\r' && input.peek() == '\n') input.get();
  if (separator == EOF || (separator != ' ' && separator != '\t' &&
                           separator != '\r' && separator != '\n')) {
    throw std::runtime_error("Malformed PPM header separator.");
  }
  if (width < 1 || height < 1 ||
      static_cast<std::uint64_t>(width) * height > 100000000ULL) {
    throw std::runtime_error("Image dimensions are invalid or too large.");
  }

  const auto pixels = static_cast<std::size_t>(width) * height;
  std::vector<std::uint8_t> rgb(pixels * 3);
  input.read(reinterpret_cast<char*>(rgb.data()),
             static_cast<std::streamsize>(rgb.size()));
  if (input.gcount() != static_cast<std::streamsize>(rgb.size())) {
    throw std::runtime_error("PPM pixel data is truncated.");
  }

  Image image{width, height, std::vector<std::uint8_t>(pixels * 4)};
  for (std::size_t i = 0; i < pixels; ++i) {
    image.rgba[4 * i] = rgb[3 * i];
    image.rgba[4 * i + 1] = rgb[3 * i + 1];
    image.rgba[4 * i + 2] = rgb[3 * i + 2];
    image.rgba[4 * i + 3] = 255;
  }
  return image;
}

Config parseArgs(int argc, char** argv) {
  Config config;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      std::cout << "Usage: vectorlab-native --input IMAGE.ppm "
                   "[--output RESULTS.csv] [--threads N] [--samples N] "
                   "[--brightness -100..100]\n";
      std::exit(0);
    }
    if (i + 1 >= argc) throw std::runtime_error("Missing value for " + arg);
    const std::string value = argv[++i];
    if (arg == "--input") config.input = value;
    else if (arg == "--output") config.output = value;
    else if (arg == "--threads") config.threads = std::stoi(value);
    else if (arg == "--samples") config.samples = std::stoi(value);
    else if (arg == "--brightness") config.brightness = std::stoi(value);
    else throw std::runtime_error("Unknown option: " + arg);
  }
  if (config.input.empty()) throw std::runtime_error("--input is required.");
  if (config.threads < 1 || config.threads > 256) {
    throw std::runtime_error("--threads must be between 1 and 256.");
  }
  if (config.samples < 1 || config.samples > 1000) {
    throw std::runtime_error("--samples must be between 1 and 1000.");
  }
  if (config.brightness < -100 || config.brightness > 100) {
    throw std::runtime_error("--brightness must be between -100 and 100.");
  }
  return config;
}

std::uint8_t gray(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
  return static_cast<std::uint8_t>((77U * r + 150U * g + 29U * b) >> 8);
}

void scalarPixel(const std::uint8_t* src, std::uint8_t* dst,
                 Operation operation, int amount) {
  if (operation == Operation::Grayscale) {
    const auto value = gray(src[0], src[1], src[2]);
    dst[0] = dst[1] = dst[2] = value;
  } else {
    for (int channel = 0; channel < 3; ++channel) {
      dst[channel] = static_cast<std::uint8_t>(
          std::clamp(static_cast<int>(src[channel]) + amount, 0, 255));
    }
  }
  dst[3] = src[3];
}

void scalar(const Image& image, std::vector<std::uint8_t>& output,
            Operation operation, int amount, int threads, bool parallel) {
  const auto pixels = static_cast<long long>(image.width) * image.height;
#if defined(_OPENMP)
  if (parallel) {
#pragma omp parallel for schedule(static) num_threads(threads)
    for (long long i = 0; i < pixels; ++i) {
      scalarPixel(image.rgba.data() + 4 * i, output.data() + 4 * i,
                  operation, amount);
    }
    return;
  }
#else
  (void)threads;
  if (parallel) {
    throw std::runtime_error("This binary was built without OpenMP support.");
  }
#endif
  for (long long i = 0; i < pixels; ++i) {
    scalarPixel(image.rgba.data() + 4 * i, output.data() + 4 * i,
                operation, amount);
  }
}

__attribute__((target("avx2")))
void avx2Block(const Image& image, std::vector<std::uint8_t>& output,
               Operation operation, int amount, long long i) {
  const __m256i p = _mm256_loadu_si256(
      reinterpret_cast<const __m256i*>(image.rgba.data() + 4 * i));
  const __m256i mask = _mm256_set1_epi32(255);
  const __m256i r = _mm256_and_si256(p, mask);
  const __m256i g = _mm256_and_si256(_mm256_srli_epi32(p, 8), mask);
  const __m256i b = _mm256_and_si256(_mm256_srli_epi32(p, 16), mask);
  __m256i rgb;
  if (operation == Operation::Grayscale) {
    const __m256i y = _mm256_srli_epi32(
        _mm256_add_epi32(
            _mm256_add_epi32(_mm256_mullo_epi32(r, _mm256_set1_epi32(77)),
                             _mm256_mullo_epi32(g, _mm256_set1_epi32(150))),
            _mm256_mullo_epi32(b, _mm256_set1_epi32(29))),
        8);
    rgb = _mm256_or_si256(y, _mm256_or_si256(_mm256_slli_epi32(y, 8),
                                              _mm256_slli_epi32(y, 16)));
  } else {
    const __m256i delta = _mm256_set1_epi32(amount);
    const __m256i lo = _mm256_setzero_si256();
    const __m256i hi = _mm256_set1_epi32(255);
    const __m256i nr = _mm256_min_epi32(hi, _mm256_max_epi32(lo, _mm256_add_epi32(r, delta)));
    const __m256i ng = _mm256_min_epi32(hi, _mm256_max_epi32(lo, _mm256_add_epi32(g, delta)));
    const __m256i nb = _mm256_min_epi32(hi, _mm256_max_epi32(lo, _mm256_add_epi32(b, delta)));
    rgb = _mm256_or_si256(nr, _mm256_or_si256(_mm256_slli_epi32(ng, 8),
                                               _mm256_slli_epi32(nb, 16)));
  }
  const __m256i alpha = _mm256_and_si256(
      p, _mm256_set1_epi32(static_cast<int>(0xff000000U)));
  _mm256_storeu_si256(reinterpret_cast<__m256i*>(output.data() + 4 * i),
                      _mm256_or_si256(rgb, alpha));
}

__attribute__((target("avx2")))
void avx2(const Image& image, std::vector<std::uint8_t>& output,
          Operation operation, int amount, int threads, bool parallel) {
  const auto pixels = static_cast<long long>(image.width) * image.height;
  const auto blocks = pixels / 8;
#if defined(_OPENMP)
  if (parallel) {
#pragma omp parallel for schedule(static) num_threads(threads)
    for (long long block = 0; block < blocks; ++block) {
      avx2Block(image, output, operation, amount, block * 8);
    }
  } else
#else
  (void)threads;
  if (parallel) throw std::runtime_error("This binary was built without OpenMP support.");
#endif
  {
    for (long long block = 0; block < blocks; ++block) {
      avx2Block(image, output, operation, amount, block * 8);
    }
  }
  for (long long i = blocks * 8; i < pixels; ++i) {
    scalarPixel(image.rgba.data() + 4 * i, output.data() + 4 * i,
                operation, amount);
  }
}

bool hasAvx2() {
#if defined(__x86_64__) || defined(__i386__)
  __builtin_cpu_init();
  return __builtin_cpu_supports("avx2");
#else
  return false;
#endif
}

const char* strategyName(Strategy strategy) {
  switch (strategy) {
    case Strategy::Scalar: return "Scalar";
    case Strategy::Avx2: return "AVX2";
    case Strategy::OpenMp: return "OpenMP scalar";
    case Strategy::OpenMpAvx2: return "OpenMP + AVX2";
  }
  return "Unknown";
}

std::uint64_t checksum(const std::vector<std::uint8_t>& bytes) {
  std::uint64_t hash = 14695981039346656037ULL;
  for (const auto byte : bytes) {
    hash ^= byte;
    hash *= 1099511628211ULL;
  }
  return hash;
}

std::string csv(const std::string& value) {
  std::string result = "\"";
  for (const char c : value) {
    if (c == '"') result += '"';
    result += c;
  }
  return result + '"';
}

void apply(const Image& image, std::vector<std::uint8_t>& output,
           Operation operation, int amount, int threads, Strategy strategy) {
  switch (strategy) {
    case Strategy::Scalar:
      scalar(image, output, operation, amount, 1, false);
      break;
    case Strategy::Avx2:
      avx2(image, output, operation, amount, 1, false);
      break;
    case Strategy::OpenMp:
      scalar(image, output, operation, amount, threads, true);
      break;
    case Strategy::OpenMpAvx2:
      avx2(image, output, operation, amount, threads, true);
      break;
  }
}

std::vector<std::string> benchmark(const Image& image, Operation operation,
                                   const Config& config, bool avx2Available) {
  std::vector<Strategy> strategies{Strategy::Scalar, Strategy::OpenMp};
  if (avx2Available) {
    strategies.push_back(Strategy::Avx2);
    strategies.push_back(Strategy::OpenMpAvx2);
  }
  std::vector<std::uint8_t> reference(image.rgba.size());
  apply(image, reference, operation, config.brightness, config.threads, Strategy::Scalar);

  std::vector<std::vector<double>> timings(strategies.size());
  std::vector<std::uint8_t> output(image.rgba.size());
  for (std::size_t i = 0; i < strategies.size(); ++i) {
    apply(image, output, operation, config.brightness, config.threads, strategies[i]);
    if (output != reference) {
      throw std::runtime_error(std::string(strategyName(strategies[i])) +
                               " output differs from scalar reference.");
    }
  }

  const auto operationSeed = operation == Operation::Grayscale ? 1U : 2U;
  std::mt19937 rng(static_cast<std::uint32_t>(
      image.width * 65537U + image.height + operationSeed * 2654435761U));
  std::vector<std::string> roundOrders;
  for (int sample = 0; sample < config.samples; ++sample) {
    std::vector<std::size_t> order(strategies.size());
    std::iota(order.begin(), order.end(), 0);
    std::shuffle(order.begin(), order.end(), rng);
    std::string roundOrder;
    for (const auto i : order) {
      if (!roundOrder.empty()) roundOrder += " > ";
      roundOrder += strategyName(strategies[i]);
      const auto start = std::chrono::steady_clock::now();
      apply(image, output, operation, config.brightness, config.threads, strategies[i]);
      const auto end = std::chrono::steady_clock::now();
      if (output != reference) {
        throw std::runtime_error(std::string(strategyName(strategies[i])) +
                                 " output changed between samples.");
      }
      timings[i].push_back(std::chrono::duration<double, std::milli>(end - start).count());
    }
    roundOrders.push_back(std::move(roundOrder));
  }

  const auto operationName = operation == Operation::Grayscale ? "grayscale" : "brightness";
  const auto scalarMedian = [] (std::vector<double> values) {
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
  }(timings[0]);
  const auto hash = std::to_string(checksum(reference));
  std::vector<std::string> rows;
  for (std::size_t i = 0; i < strategies.size(); ++i) {
    auto sorted = timings[i];
    std::sort(sorted.begin(), sorted.end());
    std::ostringstream row;
    row << csv("native") << ',' << csv(operationName) << ','
        << image.width << ',' << image.height << ',' << config.threads << ','
        << csv(strategyName(strategies[i])) << ',' << config.samples << ','
        << std::fixed << std::setprecision(6) << sorted[sorted.size() / 2] << ','
        << sorted.front() << ',' << sorted.back() << ','
        << (sorted[sorted.size() / 2] > 0 ? scalarMedian / sorted[sorted.size() / 2] : 0)
        << ',' << csv(hash) << ',' << csv(__VERSION__) << ','
        << (avx2Available ? "true" : "false") << ','
        << (
#if defined(_OPENMP)
              "true"
#else
              "false"
#endif
          ) << ',' << csv([&roundOrders] {
            std::string joined;
            for (const auto& order : roundOrders) {
              if (!joined.empty()) joined += " | ";
              joined += order;
            }
            return joined;
          }());
    rows.push_back(row.str());
  }
  return rows;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const auto config = parseArgs(argc, argv);
    const auto image = readPpm(config.input);
    const bool avx2Available = hasAvx2();
#if !defined(_OPENMP)
    if (config.threads > 1) {
      throw std::runtime_error("Build with OpenMP enabled (for GCC, pass -fopenmp).");
    }
#else
    omp_set_dynamic(0);
#endif

    std::ofstream output(config.output, std::ios::binary);
    if (!output) throw std::runtime_error("Could not open CSV output: " + config.output);
    output << "backend,operation,width,height,workers,strategy,samples,median_ms,"
              "min_ms,max_ms,speedup_vs_scalar,checksum,compiler,avx2_available,"
              "openmp_available,measurement_order\n";
    for (const auto operation : {Operation::Grayscale, Operation::Brightness}) {
      for (const auto& row : benchmark(image, operation, config, avx2Available)) {
        output << row << '\n';
      }
    }
    if (!output) throw std::runtime_error("Failed while writing benchmark CSV.");
    std::cout << "Verified scalar, "
              << (avx2Available ? "AVX2, " : "")
              << "OpenMP outputs for "
              << image.width << 'x' << image.height << " pixels. Results: "
              << config.output << '\n';
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "vectorlab-native: " << error.what() << '\n';
    return 1;
  }
}
