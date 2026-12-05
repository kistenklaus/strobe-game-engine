#include "strobe/jit/dylib.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <dlfcn.h>
#include <unistd.h>
#endif

namespace strobe::jit::detail {

#if defined(_WIN32)
using DylibHandle = HMODULE;
#else
using DylibHandle = void *;
#endif

class DylibImpl {
public:
  explicit DylibImpl(std::vector<std::byte> image) noexcept
      : m_image(std::move(image)) {}

  std::vector<std::byte> m_image;
};

class LoadedDylibImpl {
public:
#if defined(_WIN32)
  LoadedDylibImpl(DylibHandle handle,
                  std::filesystem::path backing_file) noexcept
      : m_handle(handle), m_backing_file(std::move(backing_file)) {}
#else
  explicit LoadedDylibImpl(DylibHandle handle) noexcept : m_handle(handle) {}
#endif

  LoadedDylibImpl(const LoadedDylibImpl &) = delete;
  LoadedDylibImpl &operator=(const LoadedDylibImpl &) = delete;

  ~LoadedDylibImpl() noexcept {
    if (m_handle != nullptr) {
#if defined(_WIN32)
      ::FreeLibrary(m_handle);
#else
      ::dlclose(m_handle);
#endif
    }

#if defined(_WIN32)
    std::error_code error;
    std::filesystem::remove(m_backing_file, error);
#endif
  }

  DylibHandle m_handle{};

#if defined(_WIN32)
  std::filesystem::path m_backing_file;
#endif
};

} // namespace strobe::jit::detail

namespace strobe::jit {

namespace {

std::vector<std::byte> readImage(const std::filesystem::path &path) {
  std::ifstream stream(path, std::ios::binary | std::ios::ate);
  if (!stream) {
    throw std::runtime_error("Failed to open dynamic library '" +
                             path.string() + "'");
  }

  const std::streampos end = stream.tellg();
  if (end < 0) {
    throw std::runtime_error(
        "Failed to determine the size of dynamic library '" + path.string() +
        "'");
  }

  const auto size = static_cast<std::uintmax_t>(end);
  if (size > std::numeric_limits<std::size_t>::max() ||
      size > static_cast<std::uintmax_t>(
                 std::numeric_limits<std::streamsize>::max())) {
    throw std::runtime_error("Dynamic library is too large to load: '" +
                             path.string() + "'");
  }

  std::vector<std::byte> image(static_cast<std::size_t>(size));
  stream.seekg(0, std::ios::beg);
  if (!image.empty() &&
      !stream.read(reinterpret_cast<char *>(image.data()),
                   static_cast<std::streamsize>(image.size()))) {
    throw std::runtime_error("Failed to read dynamic library '" +
                             path.string() + "'");
  }

  return image;
}

void writeImage(const std::filesystem::path &path,
                std::span<const std::byte> image) {
  if (image.size() >
      static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
    throw std::runtime_error("Dynamic library is too large to write: '" +
                             path.string() + "'");
  }

  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  if (!stream) {
    throw std::runtime_error("Failed to open dynamic library output '" +
                             path.string() + "'");
  }

  if (!image.empty()) {
    stream.write(reinterpret_cast<const char *>(image.data()),
                 static_cast<std::streamsize>(image.size()));
  }
  if (!stream) {
    throw std::runtime_error("Failed to write dynamic library output '" +
                             path.string() + "'");
  }
}

#if defined(_WIN32)

std::string windowsErrorMessage(DWORD error) {
  char *message = nullptr;
  const DWORD size = ::FormatMessageA(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
          FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, error, 0, reinterpret_cast<char *>(&message), 0, nullptr);

  std::string result =
      size == 0 ? "unknown error" : std::string(message, message + size);
  if (message != nullptr) {
    ::LocalFree(message);
  }
  return result;
}

std::filesystem::path createTemporaryFile() {
  wchar_t directory[MAX_PATH + 1];
  const DWORD directory_size = ::GetTempPathW(MAX_PATH + 1, directory);
  if (directory_size == 0 || directory_size > MAX_PATH) {
    throw std::runtime_error("Failed to find the temporary directory: " +
                             windowsErrorMessage(::GetLastError()));
  }

  wchar_t file[MAX_PATH + 1];
  if (::GetTempFileNameW(directory, L"sj", 0, file) == 0) {
    throw std::runtime_error("Failed to create a temporary dynamic library: " +
                             windowsErrorMessage(::GetLastError()));
  }
  return file;
}

#else

class TemporaryFile {
public:
  TemporaryFile() {
    const std::filesystem::path pattern =
        std::filesystem::temp_directory_path() / "strobe-jit-XXXXXX";
    std::string path = pattern.string();
    std::vector<char> buffer(path.begin(), path.end());
    buffer.push_back('\0');

    m_descriptor = ::mkstemp(buffer.data());
    if (m_descriptor == -1) {
      throw std::system_error(errno, std::generic_category(),
                              "Failed to create a temporary dynamic library");
    }
    m_path = buffer.data();
  }

  TemporaryFile(const TemporaryFile &) = delete;
  TemporaryFile &operator=(const TemporaryFile &) = delete;

  ~TemporaryFile() noexcept {
    if (m_descriptor != -1) {
      ::close(m_descriptor);
    }
    if (!m_path.empty()) {
      ::unlink(m_path.c_str());
    }
  }

  void write(std::span<const std::byte> image) {
    const std::byte *position = image.data();
    std::size_t remaining = image.size();

    while (remaining != 0) {
      const std::size_t request = std::min(
          remaining,
          static_cast<std::size_t>(std::numeric_limits<ssize_t>::max()));
      const ssize_t result = ::write(m_descriptor, position, request);
      if (result == -1) {
        if (errno == EINTR) {
          continue;
        }
        throw std::system_error(errno, std::generic_category(),
                                "Failed to write a temporary dynamic library");
      }
      if (result == 0) {
        throw std::runtime_error("Failed to write a temporary dynamic library");
      }
      position += result;
      remaining -= static_cast<std::size_t>(result);
    }
  }

  void close() {
    const int descriptor = std::exchange(m_descriptor, -1);
    if (::close(descriptor) == -1) {
      throw std::system_error(errno, std::generic_category(),
                              "Failed to close a temporary dynamic library");
    }
  }

  const std::filesystem::path &path() const noexcept { return m_path; }

private:
  int m_descriptor{-1};
  std::filesystem::path m_path;
};

#endif

} // namespace

Dylib Dylib::load(const std::filesystem::path &path) {
  return Dylib{new detail::DylibImpl(readImage(path))};
}

Dylib::Dylib(detail::DylibImpl *internal) noexcept : m_internal(internal) {}

Dylib::Dylib(Dylib &&other) noexcept
    : m_internal(std::exchange(other.m_internal, nullptr)) {}

Dylib &Dylib::operator=(Dylib &&other) noexcept {
  if (this != &other) {
    delete m_internal;
    m_internal = std::exchange(other.m_internal, nullptr);
  }
  return *this;
}

Dylib::~Dylib() noexcept { delete m_internal; }

void Dylib::write(const std::filesystem::path &path) const {
  if (m_internal == nullptr) {
    throw std::logic_error("Cannot write a moved-from dynamic library");
  }
  writeImage(path, m_internal->m_image);
}

std::span<const std::byte> Dylib::bytes() const noexcept {
  if (m_internal == nullptr) {
    return {};
  }
  return m_internal->m_image;
}

LoadedDylib Dylib::open() const {
  if (m_internal == nullptr) {
    throw std::logic_error("Cannot open a moved-from dynamic library");
  }

#if defined(_WIN32)
  const std::filesystem::path backing_file = createTemporaryFile();
  try {
    writeImage(backing_file, m_internal->m_image);
  } catch (...) {
    std::error_code error;
    std::filesystem::remove(backing_file, error);
    throw;
  }

  detail::DylibHandle handle = ::LoadLibraryW(backing_file.c_str());
  if (handle == nullptr) {
    const DWORD error_code = ::GetLastError();
    std::error_code ignored;
    std::filesystem::remove(backing_file, ignored);
    throw std::runtime_error("Failed to open dynamic library: " +
                             windowsErrorMessage(error_code));
  }

  try {
    return LoadedDylib{new detail::LoadedDylibImpl(handle, backing_file)};
  } catch (...) {
    ::FreeLibrary(handle);
    std::error_code error;
    std::filesystem::remove(backing_file, error);
    throw;
  }
#else
  TemporaryFile backing_file;
  backing_file.write(m_internal->m_image);
  backing_file.close();

  ::dlerror();
  detail::DylibHandle handle =
      ::dlopen(backing_file.path().c_str(), RTLD_NOW | RTLD_LOCAL);
  if (handle == nullptr) {
    const char *error = ::dlerror();
    throw std::runtime_error(
        "Failed to open dynamic library: " +
        std::string(error == nullptr ? "unknown error" : error));
  }

  try {
    return LoadedDylib{new detail::LoadedDylibImpl(handle)};
  } catch (...) {
    ::dlclose(handle);
    throw;
  }
#endif
}

LoadedDylib::LoadedDylib(detail::LoadedDylibImpl *internal) noexcept
    : m_internal(internal) {}

LoadedDylib::LoadedDylib(LoadedDylib &&other) noexcept
    : m_internal(std::exchange(other.m_internal, nullptr)) {}

LoadedDylib &LoadedDylib::operator=(LoadedDylib &&other) noexcept {
  if (this != &other) {
    delete m_internal;
    m_internal = std::exchange(other.m_internal, nullptr);
  }
  return *this;
}

LoadedDylib::~LoadedDylib() noexcept { delete m_internal; }

native_function LoadedDylib::get(std::string_view symbol_name) const {
  if (m_internal == nullptr) {
    throw std::logic_error("Cannot query a moved-from loaded dynamic library");
  }
  if (symbol_name.empty() || symbol_name.find('\0') != std::string_view::npos) {
    throw std::invalid_argument("Dynamic-library symbol name is invalid");
  }

  const std::string symbol(symbol_name);

#if defined(_WIN32)
  FARPROC address = ::GetProcAddress(m_internal->m_handle, symbol.c_str());
  if (address == nullptr) {
    throw std::runtime_error("Failed to find dynamic-library symbol '" +
                             symbol +
                             "': " + windowsErrorMessage(::GetLastError()));
  }
  return reinterpret_cast<native_function>(address);
#else
  ::dlerror();
  void *address = ::dlsym(m_internal->m_handle, symbol.c_str());
  const char *error = ::dlerror();
  if (error != nullptr) {
    throw std::runtime_error("Failed to find dynamic-library symbol '" +
                             symbol + "': " + error);
  }

  static_assert(sizeof(native_function) == sizeof(address));
  native_function function;
  std::memcpy(&function, &address, sizeof(function));
  return function;
#endif
}

} // namespace strobe::jit
