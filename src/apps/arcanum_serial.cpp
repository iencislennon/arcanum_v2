// Приём звука с ESP32 по USB-кабелю (прошивка с транспортом USB-Serial).
//
//   arcanum_serial check                  перезагрузить плату и показать самопроверку проводки
//   arcanum_serial monitor [сек]          логи платы + уровни каналов раз в секунду
//   arcanum_serial record <сек> [файл]    запись WAV (шаги 10 и 12)
//   arcanum_serial direction [сек]        хлопки -> задержка M1/M2 и направление (шаги 14-16)
//
// Опции: --port <порт> (по умолчанию первый найденный), --baud 2000000,
//        --spacing 0.10 (расстояние M1-M2 в метрах, для direction), --quiet (без логов платы),
//        --reset (перезагрузить плату перед началом)

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "arcanum/audio/serial_frames.hpp"
#include "arcanum/audio/udp_receiver.hpp"
#include "arcanum/audio/wav.hpp"
#include "arcanum/localization/clap_localizer.hpp"
#include "arcanum/net/serial_port.hpp"

using namespace arcanum;
using Clock = std::chrono::steady_clock;

namespace {

constexpr std::uint32_t kSampleRate = 16000;

struct Args {
  std::vector<std::string> pos;
  std::string port;
  int baud = 2000000;
  double spacing = 0.10;
  bool quiet = false;
  bool reset = false;
};

Args parse_args(int argc, char** argv) {
  Args a;
  for (int i = 1; i < argc; ++i) {
    const std::string s = argv[i];
    if (s == "--port" && i + 1 < argc) a.port = argv[++i];
    else if (s == "--baud" && i + 1 < argc) a.baud = std::atoi(argv[++i]);
    else if (s == "--spacing" && i + 1 < argc) a.spacing = std::atof(argv[++i]);
    else if (s == "--quiet") a.quiet = true;
    else if (s == "--reset") a.reset = true;
    else a.pos.push_back(s);
  }
  return a;
}

int usage() {
  std::fprintf(stderr,
               "Использование:\n"
               "  arcanum_serial check\n"
               "  arcanum_serial monitor [сек]\n"
               "  arcanum_serial record <сек> [файл.wav]\n"
               "  arcanum_serial direction [сек]\n"
               "Опции: --port <порт> --baud 2000000 --spacing 0.10 --quiet --reset\n");
  return 1;
}

double dbfs(double rms) { return 20.0 * std::log10(std::max(rms, 1.0) / 32768.0); }

// Счётчики за секунду: пакеты, пропуски, уровень каждого канала.
struct Stats {
  std::uint64_t packets = 0, lost = 0;
  std::optional<std::uint32_t> last_seq;
  std::vector<double> sum, sum_sq;
  std::vector<int> min_v, max_v;
  std::uint64_t frames = 0;
  int channels = 0;

  void add(const audio::AudioPacket& p) {
    ++packets;
    if (last_seq && p.header.sequence > *last_seq + 1) lost += p.header.sequence - *last_seq - 1;
    last_seq = p.header.sequence;
    channels = p.header.channel_count;
    if (static_cast<int>(sum.size()) != channels) {
      sum.assign(channels, 0.0);
      sum_sq.assign(channels, 0.0);
      min_v.assign(channels, 32767);
      max_v.assign(channels, -32768);
    }
    for (std::size_t i = 0; i < p.samples.size(); ++i) {
      const int k = static_cast<int>(i % channels);
      const double v = p.samples[i];
      sum[k] += v;
      sum_sq[k] += v * v;
      min_v[k] = std::min(min_v[k], static_cast<int>(p.samples[i]));
      max_v[k] = std::max(max_v[k], static_cast<int>(p.samples[i]));
    }
    frames += p.header.sample_count;
  }

  void print_and_reset(std::uint64_t crc_errors) {
    std::printf("пакетов/с=%3llu потеряно=%llu crc-ошибок=%llu |",
                static_cast<unsigned long long>(packets), static_cast<unsigned long long>(lost),
                static_cast<unsigned long long>(crc_errors));
    for (int k = 0; k < channels && frames > 0; ++k) {
      const double n = static_cast<double>(frames);
      const double mean = sum[k] / n;
      const double rms = std::sqrt(std::max(sum_sq[k] / n - mean * mean, 0.0));
      std::printf(" M%d %6.1f dBFS rms=%6.1f [%d..%d]", k + 1, dbfs(rms), rms, min_v[k], max_v[k]);
      if (min_v[k] == max_v[k]) std::printf(" ПОСТОЯННО!");
    }
    std::printf("\n");
    std::fflush(stdout);
    packets = lost = frames = 0;
    sum.assign(channels, 0.0);
    sum_sq.assign(channels, 0.0);
    min_v.assign(channels, 32767);
    max_v.assign(channels, -32768);
  }
};

std::string pick_port(const Args& a) {
  if (!a.port.empty()) return a.port;
  const auto ports = net::list_serial_ports();
  if (ports.empty()) throw std::runtime_error("не найден порт платы: подключите USB или задайте --port");
  return ports.front();
}

const char* side_text(localization::ClapDirection::Side s) {
  switch (s) {
    case localization::ClapDirection::Side::kM1: return "ближе к M1";
    case localization::ClapDirection::Side::kM2: return "ближе к M2";
    default: return "по центру";
  }
}

}  // namespace

int main(int argc, char** argv) {
  const Args a = parse_args(argc, argv);
  if (a.pos.empty()) return usage();
  std::string cmd = a.pos[0];
  if (cmd != "check" && cmd != "monitor" && cmd != "record" && cmd != "direction") return usage();
  if (cmd == "record" && a.pos.size() < 2) return usage();

  try {
    const std::string port_name = pick_port(a);
    net::SerialPort port(port_name, a.baud);
    std::printf("Порт %s, %d бод.\n", port_name.c_str(), a.baud);
    if (a.reset || cmd == "check") {
      std::printf("Перезагружаю плату (первую секунду она меряет шум: молчите)...\n");
      port.reset_board();
    }

    double seconds = a.pos.size() > 1 ? std::atof(a.pos[1].c_str()) : 0.0;
    if (cmd == "check") {  // самопроверка = монитор 4 с после перезагрузки
      cmd = "monitor";
      seconds = 4.0;
    }
    std::string out_path;
    if (cmd == "record") {
      out_path = a.pos.size() > 2 ? a.pos[2] : "recordings/serial_capture.wav";
    }

    Stats stats;
    std::optional<audio::StreamRecorder> rec;
    std::uint16_t rec_channels = 0;
    localization::ClapLocalizerParams lp;
    lp.mic_spacing_m = a.spacing;
    localization::ClapLocalizer loc(lp);
    int claps = 0;

    audio::SerialFrameParser parser(
        [&](const audio::AudioPacket& p) {
          stats.add(p);
          if (cmd == "record") {
            if (!rec) {
              rec_channels = p.header.channel_count;
              rec.emplace(rec_channels, static_cast<std::uint64_t>(seconds * kSampleRate));
            }
            rec->add(p);
          } else if (cmd == "direction" && p.header.channel_count == 2) {
            for (const auto& d : loc.feed(p.samples)) {
              ++claps;
              std::printf(">>> хлопок #%d: M2 позже M1 на %+.2f отсч. (%+.3f мс), угол %+5.1f°, %s"
                          "  [уверенность %.1f, громкость %.1f dBFS]\n",
                          claps, d.lag_samples, d.tau_s * 1000.0, d.angle_deg, side_text(d.side),
                          d.confidence, dbfs(d.peak_rms));
              std::fflush(stdout);
            }
          }
        },
        [&](const std::string& line) {
          if (!a.quiet && audio::looks_like_text(line)) {
            std::printf("[плата] %s\n", line.c_str());
            std::fflush(stdout);
          }
        });

    if (cmd == "direction") {
      std::printf("Расстояние M1-M2 = %.3f м -> максимум %.2f отсчёта задержки. Хлопайте сбоку от M1, "
                  "по центру и сбоку от M2.\n",
                  a.spacing, loc.max_lag_samples());
    }

    const auto t0 = Clock::now();
    auto last_print = t0;
    auto last_packet = t0;
    std::vector<std::uint8_t> buf(64 * 1024);
    while (true) {
      const std::size_t n = port.read(buf.data(), buf.size(), 200);
      const auto before = parser.packets();
      if (n > 0) parser.feed(buf.data(), n);
      const auto now = Clock::now();
      if (parser.packets() != before) last_packet = now;

      if (cmd != "record" && now - last_print >= std::chrono::seconds(1)) {
        if (cmd == "monitor") stats.print_and_reset(parser.crc_errors());
        last_print = now;
      }
      if (now - last_packet > std::chrono::seconds(4)) {
        std::fprintf(stderr, "Нет аудиокадров 4 с. Проверьте: прошивка с USB-Serial? скорость --baud %d?\n",
                     a.baud);
        last_packet = now;
      }
      if (cmd == "record" && rec && rec->done()) break;
      if (cmd != "record" && seconds > 0 && now - t0 >= std::chrono::duration<double>(seconds)) break;
    }

    if (cmd == "record") {
      const auto parent = std::filesystem::path(out_path).parent_path();
      if (!parent.empty()) std::filesystem::create_directories(parent);
      if (!audio::write_wav_pcm16(out_path, kSampleRate, rec_channels, rec->samples())) {
        std::fprintf(stderr, "Не удалось записать %s\n", out_path.c_str());
        return 1;
      }
      std::uint64_t gap_frames = 0;
      for (const auto& g : rec->gaps()) gap_frames += g.frame_count;
      std::printf("Готово: %s (%.2f с, каналов=%u, пакетов=%llu, пропусков=%zu / %llu кадров, "
                  "crc-ошибок=%llu)\n",
                  out_path.c_str(), static_cast<double>(rec->frames()) / kSampleRate, rec_channels,
                  static_cast<unsigned long long>(rec->packets()), rec->gaps().size(),
                  static_cast<unsigned long long>(gap_frames),
                  static_cast<unsigned long long>(parser.crc_errors()));
    }
  } catch (const std::exception& e) {
    std::fprintf(stderr, "Ошибка: %s\n", e.what());
    return 1;
  }
  return 0;
}
