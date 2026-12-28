// TlsStream backed by Mbed TLS 3.6.4 + Mozilla's embedded certificate bundle (falcon/platform/tls_http.hpp).
// Used on Windows XP (which lacks TLS 1.2) and on Android (self-contained without external OpenSSL).
#include "falcon/platform/tls_http.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincrypt.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <cerrno>
#include <csignal>
#endif

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>

extern "C" {

#ifdef _WIN32
// Mbed TLS's source of randomness (MBEDTLS_ENTROPY_HARDWARE_ALT): CryptoAPI's, which Windows 2000 has too (it has no RtlGenRandom).
int mbedtls_hardware_poll(void*, unsigned char* output, size_t length, size_t* written) {
    *written = 0;
    HCRYPTPROV provider = 0;
    if (!CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT | CRYPT_SILENT)) return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    const BOOL filled = CryptGenRandom(provider, static_cast<DWORD>(length), output);
    CryptReleaseContext(provider, 0);
    if (!filled) return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    *written = length;
    return 0;
}

// (MBEDTLS_PLATFORM_GMTIME_R_ALT: XP's gmtime keeps its answer per thread)
struct tm* mbedtls_platform_gmtime_r(const mbedtls_time_t* time, struct tm* out) {
    const time_t value = static_cast<time_t>(*time);
    const struct tm* found = std::gmtime(&value);
    if (found == nullptr) return nullptr;
    *out = *found;
    return out;
}
#else
// POSIX / Android entropy from /dev/urandom.
int mbedtls_hardware_poll(void*, unsigned char* output, size_t length, size_t* written) {
    *written = 0;
    const int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    size_t got = 0;
    while (got < length) {
        const ssize_t n = ::read(fd, output + got, length - got);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            ::close(fd);
            return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
        }
        got += static_cast<size_t>(n);
    }
    ::close(fd);
    *written = got;
    return 0;
}
#endif
}

namespace falcon {

#ifdef _WIN32
bool needsOwnTls() {
    static const bool needed = [] {
        if (const char* asked = std::getenv("FALCON_TLS"); asked != nullptr && std::strcmp(asked, "mbed") == 0) return true;
        return (GetVersion() & 0xFF) < 6;
    }();
    return needed;
}
#endif

namespace {

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket kInvalidSocket = INVALID_SOCKET;
void closeNativeSocket(NativeSocket s) { closesocket(s); }
#else
using NativeSocket = int;
constexpr NativeSocket kInvalidSocket = -1;
void closeNativeSocket(NativeSocket s) { ::close(s); }
#endif

const unsigned char kRoots[] = {
#include "falcon_cacert.inc"
};

// What every connection shares: the random generator (behind a lock: it has state) and the roots, parsed once.
struct Shared {
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;
    mbedtls_x509_crt roots;
    mbedtls_ssl_config config;
    std::mutex randomLock;
    bool ready = false;

    static int draw(void* self, unsigned char* out, size_t size) {
        Shared& shared = *static_cast<Shared*>(self);
        const std::lock_guard<std::mutex> lock(shared.randomLock);
        return mbedtls_ctr_drbg_random(&shared.random, out, size);
    }

    Shared() {
#ifdef _WIN32
        WSADATA data;
        const bool sockets = WSAStartup(MAKEWORD(2, 2), &data) == 0;
#else
        std::signal(SIGPIPE, SIG_IGN);
        const bool sockets = true;
#endif
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&random);
        mbedtls_x509_crt_init(&roots);
        mbedtls_ssl_config_init(&config);
        if (!sockets || mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy, nullptr, 0) != 0) return;
        // (a positive answer is the number of certificates it could not read: the rest are in)
        if (mbedtls_x509_crt_parse(&roots, kRoots, sizeof kRoots) < 0) return;
        if (mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) != 0) return;
        mbedtls_ssl_conf_min_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&config, &roots, nullptr);
        mbedtls_ssl_conf_rng(&config, &Shared::draw, this);
        ready = true;
    }
};

Shared& shared() {
    static Shared made;
    return made;
}

int sendBytes(void* socket, const unsigned char* data, size_t size) {
    const NativeSocket s = *static_cast<NativeSocket*>(socket);
#ifdef _WIN32
    const int sent = ::send(s, reinterpret_cast<const char*>(data), static_cast<int>(std::min<size_t>(size, 1u << 20)), 0);
    return sent == SOCKET_ERROR ? -1 : sent;
#else
    const ssize_t sent = ::send(s, data, std::min<size_t>(size, 1u << 20), MSG_NOSIGNAL);
    return sent < 0 ? -1 : static_cast<int>(sent);
#endif
}

int receiveBytes(void* socket, unsigned char* data, size_t size) {
    const NativeSocket s = *static_cast<NativeSocket*>(socket);
#ifdef _WIN32
    const int got = ::recv(s, reinterpret_cast<char*>(data), static_cast<int>(std::min<size_t>(size, 1u << 20)), 0);
    return got == SOCKET_ERROR ? -1 : got;
#else
    const ssize_t got = ::recv(s, data, std::min<size_t>(size, 1u << 20), 0);
    return got < 0 ? -1 : static_cast<int>(got);
#endif
}

NativeSocket connectSocket(const std::string& host, int port, int connectTimeoutMs, std::string& error) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found) != 0 || found == nullptr) {
        error = "no internet connection (could not find " + host + ")";
        return kInvalidSocket;
    }
    NativeSocket out = kInvalidSocket;
    for (addrinfo* a = found; a != nullptr && out == kInvalidSocket; a = a->ai_next) {
#ifdef _WIN32
        const NativeSocket candidate = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (candidate == kInvalidSocket) continue;
        u_long waiting = 1;
        ioctlsocket(candidate, FIONBIO, &waiting);
        bool connected = ::connect(candidate, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0;
        if (!connected && WSAGetLastError() == WSAEWOULDBLOCK) {
            fd_set writable, failed;
            FD_ZERO(&writable);
            FD_ZERO(&failed);
            FD_SET(candidate, &writable);
            FD_SET(candidate, &failed);
            timeval limit{connectTimeoutMs / 1000, (connectTimeoutMs % 1000) * 1000};
            connected = select(0, nullptr, &writable, &failed, &limit) == 1 && FD_ISSET(candidate, &writable);
        }
        if (connected) {
            waiting = 0;
            ioctlsocket(candidate, FIONBIO, &waiting);
            out = candidate;
        } else {
            closeNativeSocket(candidate);
        }
#else
        int type = a->ai_socktype;
#ifdef SOCK_CLOEXEC
        type |= SOCK_CLOEXEC;
#endif
        const NativeSocket candidate = ::socket(a->ai_family, type, a->ai_protocol);
        if (candidate < 0) continue;
        const int flags = fcntl(candidate, F_GETFL, 0);
        fcntl(candidate, F_SETFL, flags | O_NONBLOCK);
        int result = ::connect(candidate, a->ai_addr, a->ai_addrlen);
        if (result != 0 && errno == EINPROGRESS) {
            pollfd waiting{candidate, POLLOUT, 0};
            int problem = 0;
            socklen_t sz = sizeof problem;
            result = poll(&waiting, 1, connectTimeoutMs) == 1 && getsockopt(candidate, SOL_SOCKET, SO_ERROR, &problem, &sz) == 0 && problem == 0 ? 0 : -1;
        }
        if (result == 0) {
            fcntl(candidate, F_SETFL, flags);
            out = candidate;
        } else {
            closeNativeSocket(candidate);
        }
#endif
    }
    freeaddrinfo(found);
    if (out == kInvalidSocket) error = "could not connect to " + host;
    return out;
}

}  // namespace

struct TlsStream::Impl {
    NativeSocket socket = kInvalidSocket;
    mbedtls_ssl_context ssl{};
    bool open = false;
};

TlsStream::TlsStream() : impl_(std::make_unique<Impl>()) {}

TlsStream::~TlsStream() { close(); }

bool TlsStream::isOpen() const { return impl_->open; }

void TlsStream::close() {
    if (impl_->open) mbedtls_ssl_close_notify(&impl_->ssl);
    if (impl_->socket != kInvalidSocket) {
        closeNativeSocket(impl_->socket);
        impl_->socket = kInvalidSocket;
        mbedtls_ssl_free(&impl_->ssl);
    }
    impl_->open = false;
    buffered_.clear();
    bufferedAt_ = 0;
}

bool TlsStream::connect(const std::string& host, int port, int connectTimeoutMs, int ioTimeoutMs, std::string& error) {
    close();
    Shared& all = shared();
    if (!all.ready) {
        error = "the secure connection cannot start";
        return false;
    }
    const NativeSocket socket = connectSocket(host, port, connectTimeoutMs, error);
    if (socket == kInvalidSocket) return false;
    impl_->socket = socket;
#ifdef _WIN32
    const DWORD limit = static_cast<DWORD>(ioTimeoutMs);
    setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&limit), sizeof limit);
    setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&limit), sizeof limit);
#else
    const int one = 1;
    setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    timeval limit{ioTimeoutMs / 1000, (ioTimeoutMs % 1000) * 1000};
    setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit);
#endif

    mbedtls_ssl_init(&impl_->ssl);
    if (mbedtls_ssl_setup(&impl_->ssl, &all.config) != 0 || mbedtls_ssl_set_hostname(&impl_->ssl, host.c_str()) != 0) {
        error = "the secure connection cannot start";
        close();
        return false;
    }
    mbedtls_ssl_set_bio(&impl_->ssl, &impl_->socket, sendBytes, receiveBytes, nullptr);
    const int result = mbedtls_ssl_handshake(&impl_->ssl);
    if (result != 0) {
        if (mbedtls_ssl_get_verify_result(&impl_->ssl) != 0 && mbedtls_ssl_get_verify_result(&impl_->ssl) != 0xFFFFFFFFu) {
            error = "the certificate of " + host + " is not accepted (check the device date and time)";
        } else {
            char words[128] = {};
            mbedtls_strerror(result, words, sizeof words);
            error = "the secure connection to " + host + " failed (" + words + ")";
        }
        close();
        return false;
    }
    impl_->open = true;
    return true;
}

bool TlsStream::writeAll(const char* data, std::size_t size) {
    if (!impl_->open) return false;
    std::size_t sent = 0;
    while (sent < size) {
        const int written = mbedtls_ssl_write(&impl_->ssl, reinterpret_cast<const unsigned char*>(data + sent), size - sent);
        if (written <= 0) return false;
        sent += static_cast<std::size_t>(written);
    }
    return true;
}

int TlsStream::receive(char* buffer, std::size_t size) {
    if (!impl_->open) return -1;
    const int got = mbedtls_ssl_read(&impl_->ssl, reinterpret_cast<unsigned char*>(buffer), size);
    if (got > 0) return got;
    // (a server that closes without the TLS goodbye has ended its answer too: the HTTP layer checks the lengths)
    return got == 0 || got == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || got == MBEDTLS_ERR_SSL_CONN_EOF ? 0 : -1;
}

}  // namespace falcon
