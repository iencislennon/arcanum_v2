// Шаг 10: принимает UDP-поток от ESP32 и сохраняет WAV (16000 Гц).
// Запуск: record_wav [порт=5005] [секунд=10] [файл=recordings/capture.wav]

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <string>

#include "arcanum/audio/udp_receiver.hpp"
#include "arcanum/audio/wav.hpp"

int main(int argc, char** argv) {
  const auto port = static_cast<std::uint16_t>(argc > 1 ? std::atoi(argv[1]) : 5005);
  const int seconds = argc > 2 ? std::atoi(argv[2]) : 10;
  const std::string out = argc > 3 ? argv[3] : "recordings/capture.wav";
  constexpr std::uint32_t kSampleRate = 16000;

  try {
    arcanum::audio::UdpReceiver rx(port);
    std::printf("Жду пакеты на UDP :%u, запишу %d с -> %s\n", port, seconds, out.c_str());

    std::optional<arcanum::audio::StreamRecorder> rec;
    std::uint16_t channels = 0;
    auto last_report = std::chrono::steady_clock::now();
    auto last_packet = last_report;

    while (!rec || !rec->done()) {
      auto p = rx.receive(500);
      const auto now = std::chrono::steady_clock::now();
      if (!p) {
        if (now - last_packet > std::chrono::seconds(5)) {
          std::fprintf(stderr, "Пакетов нет 5 с. Проверьте IP/порт в menuconfig и брандмауэр.\n");
          if (!rec) return 2;
          break;
        }
        continue;
      }
      last_packet = now;
      if (!rec) {
        channels = p->header.channel_count;
        rec.emplace(channels, static_cast<std::uint64_t>(seconds) * kSampleRate);
        std::printf("Поток: node=%u session=%u каналов=%u\n", p->header.node_id,
                    p->header.session_id, channels);
      }
      rec->add(*p);
      if (now - last_report > std::chrono::seconds(1)) {
        std::printf("  %.1f / %d с, пропусков=%zu\n", static_cast<double>(rec->frames()) / kSampleRate,
                    seconds, rec->gaps().size());
        last_report = now;
      }
    }

    const auto parent = std::filesystem::path(out).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent);
    if (!arcanum::audio::write_wav_pcm16(out, kSampleRate, channels, rec->samples())) {
      std::fprintf(stderr, "Не удалось записать %s\n", out.c_str());
      return 1;
    }
    std::uint64_t gap_frames = 0;
    for (const auto& g : rec->gaps()) gap_frames += g.frame_count;
    std::printf("Готово: %s  (%.2f с, пакетов=%llu, пропусков=%zu / %llu кадров, отвергнуто=%llu, "
                "битых=%llu)\n",
                out.c_str(), static_cast<double>(rec->frames()) / kSampleRate,
                static_cast<unsigned long long>(rec->packets()), rec->gaps().size(),
                static_cast<unsigned long long>(gap_frames),
                static_cast<unsigned long long>(rec->rejected()),
                static_cast<unsigned long long>(rx.invalid_packets()));
  } catch (const std::exception& e) {
    std::fprintf(stderr, "Ошибка: %s\n", e.what());
    return 1;
  }
  return 0;
}
