#include "arcanum/net/serial_port.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>
#ifdef __APPLE__
#include <IOKit/serial/ioss.h>
#endif
#endif

namespace arcanum::net {

#ifdef _WIN32

SerialPort::SerialPort(const std::string& path, int baud) {
  const std::string full = path.rfind("\\\\.\\", 0) == 0 ? path : "\\\\.\\" + path;
  HANDLE h = CreateFileA(full.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0,
                         nullptr);
  if (h == INVALID_HANDLE_VALUE) throw std::runtime_error("не удалось открыть " + path);
  DCB dcb = {};
  dcb.DCBlength = sizeof(dcb);
  GetCommState(h, &dcb);
  dcb.BaudRate = static_cast<DWORD>(baud);
  dcb.ByteSize = 8;
  dcb.Parity = NOPARITY;
  dcb.StopBits = ONESTOPBIT;
  dcb.fBinary = TRUE;
  dcb.fDtrControl = DTR_CONTROL_DISABLE;
  dcb.fRtsControl = RTS_CONTROL_DISABLE;
  dcb.fOutxCtsFlow = FALSE;
  dcb.fOutxDsrFlow = FALSE;
  if (!SetCommState(h, &dcb)) {
    CloseHandle(h);
    throw std::runtime_error("порт " + path + " не принял скорость " + std::to_string(baud));
  }
  SetupComm(h, 1 << 20, 4096);
  PurgeComm(h, PURGE_RXCLEAR);
  handle_ = reinterpret_cast<std::intptr_t>(h);
}

SerialPort::~SerialPort() { CloseHandle(reinterpret_cast<HANDLE>(handle_)); }

std::size_t SerialPort::read(std::uint8_t* buf, std::size_t max, int timeout_ms) {
  HANDLE h = reinterpret_cast<HANDLE>(handle_);
  COMMTIMEOUTS t = {};
  t.ReadIntervalTimeout = MAXDWORD;
  t.ReadTotalTimeoutMultiplier = MAXDWORD;
  t.ReadTotalTimeoutConstant = static_cast<DWORD>(timeout_ms);
  SetCommTimeouts(h, &t);
  DWORD got = 0;
  if (!ReadFile(h, buf, static_cast<DWORD>(max), &got, nullptr)) {
    throw std::runtime_error("ошибка чтения порта");
  }
  return got;
}

void SerialPort::reset_board() {
  HANDLE h = reinterpret_cast<HANDLE>(handle_);
  EscapeCommFunction(h, CLRDTR);
  EscapeCommFunction(h, SETRTS);  // EN = 0
  Sleep(100);
  EscapeCommFunction(h, CLRRTS);  // EN = 1, IO0 = 1 -> обычная загрузка
  PurgeComm(h, PURGE_RXCLEAR);
}

std::vector<std::string> list_serial_ports() {
  std::vector<std::string> out;
  char target[512];
  for (int i = 1; i <= 64; ++i) {
    const std::string name = "COM" + std::to_string(i);
    if (QueryDosDeviceA(name.c_str(), target, sizeof(target)) != 0) out.push_back(name);
  }
  return out;
}

#else

namespace {

#ifndef __APPLE__
speed_t to_speed(int baud) {
  switch (baud) {
    case 115200: return B115200;
    case 230400: return B230400;
    case 460800: return B460800;
    case 921600: return B921600;
    case 1000000: return B1000000;
    case 1500000: return B1500000;
    case 2000000: return B2000000;
    default: throw std::runtime_error("неподдерживаемая скорость " + std::to_string(baud));
  }
}
#endif

}  // namespace

SerialPort::SerialPort(const std::string& path, int baud) {
  const int fd = ::open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
  if (fd < 0) throw std::runtime_error("не удалось открыть " + path + ": " + std::strerror(errno));

  termios tio = {};
  tcgetattr(fd, &tio);
  cfmakeraw(&tio);
  tio.c_cflag |= CLOCAL | CREAD;
  tio.c_cflag &= ~CRTSCTS;
  tio.c_cc[VMIN] = 0;
  tio.c_cc[VTIME] = 0;
#ifdef __APPLE__
  // macOS: нестандартные скорости (1-2 Мбод) задаются отдельным ioctl после tcsetattr.
  cfsetspeed(&tio, B115200);
  tcsetattr(fd, TCSANOW, &tio);
  speed_t speed = static_cast<speed_t>(baud);
  if (ioctl(fd, IOSSIOSPEED, &speed) == -1) {
    ::close(fd);
    throw std::runtime_error("порт " + path + " не принял скорость " + std::to_string(baud));
  }
#else
  cfsetispeed(&tio, to_speed(baud));
  cfsetospeed(&tio, to_speed(baud));
  if (tcsetattr(fd, TCSANOW, &tio) != 0) {
    ::close(fd);
    throw std::runtime_error("порт " + path + " не принял настройки");
  }
#endif
  // Обе линии сразу вниз: EN и IO0 платы отпущены, плата работает в обычном режиме.
  int bits = TIOCM_DTR | TIOCM_RTS;
  ioctl(fd, TIOCMBIC, &bits);
  tcflush(fd, TCIFLUSH);
  handle_ = fd;
}

SerialPort::~SerialPort() { ::close(static_cast<int>(handle_)); }

std::size_t SerialPort::read(std::uint8_t* buf, std::size_t max, int timeout_ms) {
  const int fd = static_cast<int>(handle_);
  fd_set set;
  FD_ZERO(&set);
  FD_SET(fd, &set);
  timeval tv = {};
  tv.tv_sec = timeout_ms / 1000;
  tv.tv_usec = (timeout_ms % 1000) * 1000;
  const int r = select(fd + 1, &set, nullptr, nullptr, &tv);
  if (r < 0) {
    if (errno == EINTR) return 0;
    throw std::runtime_error(std::string("ошибка порта: ") + std::strerror(errno));
  }
  if (r == 0) return 0;
  const ssize_t n = ::read(fd, buf, max);
  if (n < 0) {
    if (errno == EAGAIN || errno == EINTR) return 0;
    throw std::runtime_error(std::string("ошибка чтения порта: ") + std::strerror(errno));
  }
  if (n == 0) throw std::runtime_error("порт закрылся (плату отключили?)");
  return static_cast<std::size_t>(n);
}

void SerialPort::reset_board() {
  const int fd = static_cast<int>(handle_);
  int dtr = TIOCM_DTR;
  int rts = TIOCM_RTS;
  ioctl(fd, TIOCMBIC, &dtr);
  ioctl(fd, TIOCMBIS, &rts);  // EN = 0
  usleep(100 * 1000);
  ioctl(fd, TIOCMBIC, &rts);  // EN = 1, IO0 = 1 -> обычная загрузка
  tcflush(fd, TCIFLUSH);
}

std::vector<std::string> list_serial_ports() {
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator("/dev", ec)) {
    const std::string name = e.path().filename().string();
    for (const char* prefix : {"cu.usbserial", "cu.wchusbserial", "cu.SLAB_USBtoUART",
                               "cu.usbmodem", "ttyUSB", "ttyACM"}) {
      if (name.rfind(prefix, 0) == 0) out.push_back(e.path().string());
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

#endif

}  // namespace arcanum::net
