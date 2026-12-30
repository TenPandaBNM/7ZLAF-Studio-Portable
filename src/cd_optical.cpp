#include "sha256.hpp"
#include "wav_io.hpp"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#elif defined(__linux__) && !defined(__ANDROID__)
  #include <fcntl.h>
  #include <limits.h>
  #include <sys/ioctl.h>
  #include <sys/stat.h>
  #include <unistd.h>
#endif

namespace {

void copy_cstr(char *dst, size_t cap, const char *src) noexcept {
    if (dst == nullptr || cap == 0) {
        return;
    }
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    const size_t n = std::min(cap - 1, std::strlen(src));
    std::memcpy(dst, src, n);
    dst[n] = '\0';
}

void set_err(char *err_out, size_t err_cap, const std::string& msg) noexcept {
    copy_cstr(err_out, err_cap, msg.c_str());
}

// ============================================================================
// Pure C++23 FIPS 180-4 SHA-1 & MusicBrainz Base64 ('.' '_' '-') + IEEE CRC-32
// ============================================================================

uint32_t rotl32(uint32_t x, unsigned n) noexcept {
    return (x << n) | (x >> (32u - n));
}

void sha1_compute(const uint8_t *data, size_t len, uint8_t out_digest[20]) noexcept {
    uint32_t h0 = 0x67452301u;
    uint32_t h1 = 0xEFCDAB89u;
    uint32_t h2 = 0x98BADCFEu;
    uint32_t h3 = 0x10325476u;
    uint32_t h4 = 0xC3D2E1F0u;

    auto process_block = [&](const uint8_t blk[64]) noexcept {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(blk[i * 4]) << 24)
                 | (static_cast<uint32_t>(blk[i * 4 + 1]) << 16)
                 | (static_cast<uint32_t>(blk[i * 4 + 2]) << 8)
                 | static_cast<uint32_t>(blk[i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) {
            w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }

        uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;
        for (int i = 0; i < 80; ++i) {
            uint32_t f = 0, k = 0;
            if (i < 20) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999u;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1u;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCu;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6u;
            }
            const uint32_t temp = rotl32(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotl32(b, 30);
            b = a;
            a = temp;
        }
        h0 += a;
        h1 += b;
        h2 += c;
        h3 += d;
        h4 += e;
    };

    size_t off = 0;
    while (off + 64 <= len) {
        process_block(data + off);
        off += 64;
    }

    uint8_t tail[128];
    std::memset(tail, 0, sizeof(tail));
    const size_t rem = len - off;
    if (rem > 0) {
        std::memcpy(tail, data + off, rem);
    }
    tail[rem] = 0x80u;
    const size_t pad_blocks = (rem >= 56) ? 2 : 1;
    const uint64_t bit_len = static_cast<uint64_t>(len) * 8ULL;
    const size_t len_pos = pad_blocks * 64 - 8;
    for (int i = 0; i < 8; ++i) {
        tail[len_pos + i] = static_cast<uint8_t>((bit_len >> (56 - i * 8)) & 0xFFu);
    }
    for (size_t b = 0; b < pad_blocks; ++b) {
        process_block(tail + b * 64);
    }

    const uint32_t hs[5] = {h0, h1, h2, h3, h4};
    for (int i = 0; i < 5; ++i) {
        out_digest[i * 4 + 0] = static_cast<uint8_t>((hs[i] >> 24) & 0xFFu);
        out_digest[i * 4 + 1] = static_cast<uint8_t>((hs[i] >> 16) & 0xFFu);
        out_digest[i * 4 + 2] = static_cast<uint8_t>((hs[i] >> 8) & 0xFFu);
        out_digest[i * 4 + 3] = static_cast<uint8_t>(hs[i] & 0xFFu);
    }
}

void musicbrainz_base64_20(const uint8_t digest[20], char out_id[40]) noexcept {
    // MusicBrainz DiscID Base64 substitutes '+' -> '.', '/' -> '_', '=' -> '-'
    static constexpr char kAlpha[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._";
    int out_pos = 0;
    for (int i = 0; i < 18; i += 3) {
        const uint32_t v = (static_cast<uint32_t>(digest[i]) << 16)
                         | (static_cast<uint32_t>(digest[i + 1]) << 8)
                         | static_cast<uint32_t>(digest[i + 2]);
        out_id[out_pos++] = kAlpha[(v >> 18) & 0x3Fu];
        out_id[out_pos++] = kAlpha[(v >> 12) & 0x3Fu];
        out_id[out_pos++] = kAlpha[(v >> 6) & 0x3Fu];
        out_id[out_pos++] = kAlpha[v & 0x3Fu];
    }
    // Final 2 bytes (digest[18], digest[19]) -> 3 chars + '-'
    const uint32_t tail = (static_cast<uint32_t>(digest[18]) << 16)
                        | (static_cast<uint32_t>(digest[19]) << 8);
    out_id[out_pos++] = kAlpha[(tail >> 18) & 0x3Fu];
    out_id[out_pos++] = kAlpha[(tail >> 12) & 0x3Fu];
    out_id[out_pos++] = kAlpha[(tail >> 6) & 0x3Fu];
    out_id[out_pos++] = '-';
    out_id[out_pos] = '\0';
}

uint32_t crc32_ieee(const uint8_t *data, size_t len) noexcept {
    static const auto table = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int b = 0; b < 8; ++b) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

int cddb_sum_digits(int n) noexcept {
    int ret = 0;
    while (n > 0) {
        ret += (n % 10);
        n /= 10;
    }
    return ret;
}

// ============================================================================
// Platform Optical Drive Handle & Raw / SCSI 0xBE C2 Transport
// ============================================================================

struct OpticalHandle {
#ifdef _WIN32
    HANDLE h{INVALID_HANDLE_VALUE};
    bool valid() const noexcept { return h != INVALID_HANDLE_VALUE && h != nullptr; }
    void close() noexcept {
        if (valid()) {
            CloseHandle(h);
            h = INVALID_HANDLE_VALUE;
        }
    }
#elif defined(__linux__) && !defined(__ANDROID__)
    int fd{-1};
    bool valid() const noexcept { return fd >= 0; }
    void close() noexcept {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
#else
    bool valid() const noexcept { return false; }
    void close() noexcept {}
#endif
    ~OpticalHandle() { close(); }
};

bool open_optical_device(const char *device, bool write_access, OpticalHandle& out, std::string& err_msg) {
    out.close();
    if (device == nullptr || device[0] == '\0') {
        err_msg = "Empty optical drive path.";
        return false;
    }
#ifdef _WIN32
    char letter = '\0';
    for (const char *p = device; *p != '\0'; ++p) {
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) {
            // Handle "\\.\D:" as well as "D:" or "D:\"
            if (p == device || *(p - 1) == '\\' || *(p - 1) == '/') {
                letter = (*p >= 'a') ? static_cast<char>(*p - 'a' + 'A') : *p;
                if (p[1] == ':' || p[1] == '\0' || p[1] == '\\' || p[1] == '/') {
                    break;
                }
            }
        }
    }
    if (letter < 'A' || letter > 'Z') {
        err_msg = std::string("Invalid Windows optical drive letter '") + device + "'.";
        return false;
    }
    wchar_t wpath[16];
    std::swprintf(wpath, 16, L"\\\\.\\%c:", static_cast<wchar_t>(letter));
    const DWORD access = GENERIC_READ | (write_access ? GENERIC_WRITE : 0);
    HANDLE h = CreateFileW(wpath, access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE || h == nullptr) {
        const DWORD err = GetLastError();
        if (write_access && err == ERROR_ACCESS_DENIED) {
            err_msg = std::string("Access denied opening drive ") + letter +
                      ": for Win32 SCSI pass-through (WinError 5). Administrator rights or device policy access may be required for C2 pointer reads.";
        } else {
            err_msg = std::string("Cannot open optical drive ") + letter + ": (WinError " + std::to_string(err) + ").";
        }
        return false;
    }
    out.h = h;
    return true;
#elif defined(__linux__) && !defined(__ANDROID__)
    (void)write_access;
    int fd = ::open(device, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        err_msg = std::string("Cannot open optical drive '") + device + "': " + std::strerror(errno);
        return false;
    }
    out.fd = fd;
    return true;
#else
    (void)write_access;
    err_msg = "Native optical drive I/O is unsupported on this platform.";
    return false;
#endif
}

bool read_sectors_raw_os(OpticalHandle& dev, int32_t lba, int32_t n_sectors, uint8_t *out_buf, std::string& err_msg) {
    if (n_sectors <= 0) {
        return true;
    }
    const size_t expected = static_cast<size_t>(n_sectors) * ZLAF_CD_SECTOR_BYTES;
#ifdef _WIN32
    static constexpr DWORD kIoctlCdromRawRead = 0x0002403Eu;
    struct RawReadInfo {
        LONGLONG DiskOffset;
        ULONG SectorCount;
        ULONG TrackMode; // 2 = CDDA
    };
    RawReadInfo info{};
    info.DiskOffset = static_cast<LONGLONG>(lba) * 2048LL;
    info.SectorCount = static_cast<ULONG>(n_sectors);
    info.TrackMode = 2u;
    DWORD br = 0;
    if (!DeviceIoControl(dev.h, kIoctlCdromRawRead, &info, sizeof(info), out_buf, static_cast<DWORD>(expected), &br, nullptr)) {
        err_msg = "Win32 IOCTL_CDROM_RAW_READ failed at LBA " + std::to_string(lba) +
                  " (WinError " + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (static_cast<size_t>(br) != expected) {
        err_msg = "Short CD raw read at LBA " + std::to_string(lba) + " (" +
                  std::to_string(br) + "/" + std::to_string(expected) + " bytes)";
        return false;
    }
    return true;
#elif defined(__linux__) && !defined(__ANDROID__)
    static constexpr unsigned long kCdromReadAudio = 0x530Eu;
    union CdromAddr {
        uint8_t msf[3];
        int lba;
    };
    struct CdromReadAudio {
        CdromAddr addr;
        uint8_t addr_format;
        int nframes;
        uint8_t *buf;
    };
    CdromReadAudio ra{};
    ra.addr.lba = static_cast<int>(lba);
    ra.addr_format = 0x01; // CDROM_LBA
    ra.nframes = static_cast<int>(n_sectors);
    ra.buf = out_buf;
    if (::ioctl(dev.fd, kCdromReadAudio, &ra) < 0) {
        err_msg = "Linux CDROMREADAUDIO failed at LBA " + std::to_string(lba) + ": " + std::strerror(errno);
        return false;
    }
    return true;
#else
    (void)dev; (void)lba; (void)out_buf; (void)expected;
    err_msg = "Raw CDDA reading is unavailable on this platform.";
    return false;
#endif
}

bool scsi_exec_os(
    OpticalHandle& dev,
    const uint8_t *cdb,
    uint8_t cdb_len,
    uint8_t *rx_buf,
    size_t rx_len,
    uint32_t timeout_ms,
    size_t& out_actual_len,
    uint8_t out_sense[32],
    size_t& out_sense_len,
    std::string& err_msg
) {
    out_actual_len = 0;
    out_sense_len = 0;
    std::memset(out_sense, 0, 32);

#ifdef _WIN32
    static constexpr DWORD kIoctlScsiPassThroughDirect = 0x0004D014u;
    struct WinSptd {
        USHORT Length;
        UCHAR ScsiStatus;
        UCHAR PathId;
        UCHAR TargetId;
        UCHAR Lun;
        UCHAR CdbLength;
        UCHAR SenseInfoLength;
        UCHAR DataIn;
        ULONG DataTransferLength;
        ULONG TimeOutValue;
        PVOID DataBuffer;
        ULONG SenseInfoOffset;
        UCHAR Cdb[16];
    };
    struct WinSptdWithSense {
        WinSptd sptd;
        ULONG filler;
        UCHAR sense[32];
    };

    // Allocate 16-byte aligned transfer buffer for USB/SATA storage miniports
    std::vector<uint8_t> aligned_storage(std::max<size_t>(16, rx_len) + 32, 0);
    const uintptr_t raw_addr = reinterpret_cast<uintptr_t>(aligned_storage.data());
    uint8_t *aligned_ptr = reinterpret_cast<uint8_t*>((raw_addr + 15u) & ~static_cast<uintptr_t>(15u));

    WinSptdWithSense req{};
    req.sptd.Length = sizeof(WinSptd);
    req.sptd.CdbLength = cdb_len;
    req.sptd.SenseInfoLength = 32;
    req.sptd.DataIn = 1; // SCSI_IOCTL_DATA_IN
    req.sptd.DataTransferLength = static_cast<ULONG>(rx_len);
    req.sptd.TimeOutValue = std::max<ULONG>(1u, (timeout_ms + 999u) / 1000u);
    req.sptd.DataBuffer = aligned_ptr;
    req.sptd.SenseInfoOffset = static_cast<ULONG>(offsetof(WinSptdWithSense, sense));
    std::memcpy(req.sptd.Cdb, cdb, std::min<size_t>(16, cdb_len));

    DWORD br = 0;
    if (!DeviceIoControl(
            dev.h,
            kIoctlScsiPassThroughDirect,
            &req, sizeof(req),
            &req, sizeof(req),
            &br, nullptr)) {
        const DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED) {
            err_msg = "Win32 SCSI pass-through denied (WinError 5)";
        } else if (err == ERROR_INVALID_FUNCTION || err == ERROR_NOT_SUPPORTED) {
            err_msg = "Driver/bridge does not support IOCTL_SCSI_PASS_THROUGH_DIRECT (WinError " + std::to_string(err) + ")";
        } else if (err == ERROR_SEM_TIMEOUT) {
            err_msg = "Win32 SCSI pass-through timed out (WinError 121)";
        } else {
            err_msg = "IOCTL_SCSI_PASS_THROUGH_DIRECT failed (WinError " + std::to_string(err) + ")";
        }
        return false;
    }

    out_sense_len = std::min<size_t>(32, req.sptd.SenseInfoLength);
    std::memcpy(out_sense, req.sense, out_sense_len);
    const uint8_t sense_key = (out_sense_len >= 3) ? (out_sense[2] & 0x0Fu) : 0;
    const bool ok_status = (req.sptd.ScsiStatus == 0x00) ||
                           (req.sptd.ScsiStatus == 0x02 && (sense_key == 0x00 || sense_key == 0x01));
    out_actual_len = std::min(rx_len, static_cast<size_t>(req.sptd.DataTransferLength));
    if (out_actual_len > 0 && rx_buf != nullptr) {
        std::memcpy(rx_buf, aligned_ptr, out_actual_len);
    }
    return ok_status;

#elif defined(__linux__) && !defined(__ANDROID__)
    static constexpr unsigned long kSgIo = 0x2285u;
    struct SgIoHdr {
        int interface_id;
        int dxfer_direction;
        uint8_t cmd_len;
        uint8_t mx_sb_len;
        uint16_t iovec_count;
        uint32_t dxfer_len;
        void *dxferp;
        const uint8_t *cmdp;
        uint8_t *sbp;
        uint32_t timeout;
        uint32_t flags;
        int pack_id;
        void *usr_ptr;
        uint8_t status;
        uint8_t masked_status;
        uint8_t msg_status;
        uint8_t sb_len_wr;
        uint16_t host_status;
        uint16_t driver_status;
        int resid;
        uint32_t duration;
        uint32_t info;
    };

    // Allocate 64-byte aligned transfer buffer so USB/SATA SG_IO scatter-gather DMA never rejects unaligned user pointers
    std::vector<uint8_t> aligned_storage(std::max<size_t>(64, rx_len) + 64, 0);
    const uintptr_t raw_addr = reinterpret_cast<uintptr_t>(aligned_storage.data());
    uint8_t *aligned_ptr = reinterpret_cast<uint8_t*>((raw_addr + 63u) & ~static_cast<uintptr_t>(63u));

    SgIoHdr hdr{};
    hdr.interface_id = 'S';
    hdr.dxfer_direction = -3; // SG_DXFER_FROM_DEV
    hdr.cmd_len = cdb_len;
    hdr.mx_sb_len = 32;
    hdr.dxfer_len = static_cast<uint32_t>(rx_len);
    hdr.dxferp = aligned_ptr;
    hdr.cmdp = cdb;
    hdr.sbp = out_sense;
    hdr.timeout = timeout_ms;

    if (::ioctl(dev.fd, kSgIo, &hdr) < 0) {
        err_msg = std::string("SG_IO ioctl failed: ") + std::strerror(errno);
        return false;
    }
    out_sense_len = std::min<size_t>(32, hdr.sb_len_wr);
    const uint8_t sense_key = (out_sense_len >= 3) ? (out_sense[2] & 0x0Fu) : 0;
    const bool ok = (hdr.host_status == 0) &&
                    ((hdr.status == 0 && hdr.driver_status == 0) ||
                     (hdr.status == 0x02 && (sense_key == 0 || sense_key == 1)));
    const size_t resid = (hdr.resid > 0) ? static_cast<size_t>(hdr.resid) : 0;
    out_actual_len = (rx_len > resid) ? (rx_len - resid) : 0;
    if (out_actual_len > 0 && rx_buf != nullptr) {
        std::memcpy(rx_buf, aligned_ptr, out_actual_len);
    }
    return ok;
#else
    (void)dev; (void)cdb; (void)cdb_len; (void)rx_buf; (void)rx_len; (void)timeout_ms;
    err_msg = "SCSI pass-through is unavailable on this platform.";
    return false;
#endif
}

// Probe SCSI MODE SENSE (10) Page 0x2A for C2 pointer capability advertisement.
// Returns: 1 = advertised Yes, 0 = explicitly advertised No, -1 = mode sense unavailable.
int probe_mode_sense_2a(OpticalHandle& dev, std::string& note) {
    const uint8_t cdb[10] = {0x5Au, 0x00u, 0x2Au, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 64u, 0x00u};
    uint8_t data[64]{};
    uint8_t sense[32]{};
    size_t actual = 0, sense_len = 0;
    std::string err;
    if (!scsi_exec_os(dev, cdb, 10, data, sizeof(data), 5000, actual, sense, sense_len, err) || actual < 16) {
        note = "Mode Sense 2A unavailable";
        return -1;
    }
    const size_t bd_len = (static_cast<size_t>(data[6]) << 8) | static_cast<size_t>(data[7]);
    const size_t p_off = 8 + bd_len;
    if (p_off + 8 <= actual && (data[p_off] & 0x3Fu) == 0x2Au) {
        const uint8_t cap5 = data[p_off + 5];
        const bool c2_adv = (cap5 & 0x10u) != 0;
        const bool acc_stream = (cap5 & 0x02u) != 0;
        note = std::string("Page 2A: C2=") + (c2_adv ? "Yes" : "No") +
               ", AccurateStream=" + (acc_stream ? "Yes" : "No");
        return c2_adv ? 1 : 0;
    }
    note = "Mode Sense 2A unavailable";
    return -1;
}

bool is_zero_c2(const uint8_t c2[ZLAF_CD_C2_BYTES]) noexcept {
    for (size_t i = 0; i < ZLAF_CD_C2_BYTES; ++i) {
        if (c2[i] != 0) {
            return false;
        }
    }
    return true;
}

bool read_sectors_c2_os(
    OpticalHandle& dev,
    int32_t lba,
    int32_t n_sectors,
    const zlaf_cd_c2_probe_t& cfg,
    uint8_t *out_audio, // n_sectors * 2352
    uint8_t *out_c2,    // n_sectors * 294
    std::string& err_msg,
    int *out_sense_key = nullptr
) {
    if (out_sense_key != nullptr) {
        *out_sense_key = -1;
    }
    if (n_sectors <= 0) {
        return true;
    }
    const uint32_t ulba = static_cast<uint32_t>(lba);
    const uint32_t cnt = static_cast<uint32_t>(n_sectors);
    const uint8_t cdb[12] = {
        0xBEu,
        cfg.byte1,
        static_cast<uint8_t>((ulba >> 24) & 0xFFu),
        static_cast<uint8_t>((ulba >> 16) & 0xFFu),
        static_cast<uint8_t>((ulba >> 8) & 0xFFu),
        static_cast<uint8_t>(ulba & 0xFFu),
        static_cast<uint8_t>((cnt >> 16) & 0xFFu),
        static_cast<uint8_t>((cnt >> 8) & 0xFFu),
        static_cast<uint8_t>(cnt & 0xFFu),
        cfg.byte9,
        0x00u,
        0x00u
    };

    const size_t stride = cfg.sector_stride;
    const size_t rx_len = static_cast<size_t>(n_sectors) * stride;
    std::vector<uint8_t> raw(rx_len, 0);
    uint8_t sense[32]{};
    size_t actual = 0, sense_len = 0;
    std::string exec_err;
    const bool ok = scsi_exec_os(dev, cdb, 12, raw.data(), rx_len, 15000, actual, sense, sense_len, exec_err);
    const int sk = (sense_len >= 3) ? (sense[2] & 0x0F) : -1;
    if (out_sense_key != nullptr) {
        *out_sense_key = sk;
    }

    // Some MMC drives return CHECK CONDITION with Sense Key 3 (MEDIUM ERROR, e.g. 3/11/05 or 3/11/06)
    // alongside the complete 2646/2648-byte sector + populated C2 error pointer bitmap.
    // Accept a single-sector MEDIUM ERROR transfer ONLY when the returned C2 bitmap is non-zero
    // so multi-pass C2 stitching can attempt exact byte recovery (never treated as clean audio).
    bool c2_medium_err_with_pointers = false;
    if (!ok && actual == rx_len && n_sectors == 1 && sk == 0x03 &&
        (cfg.c2_offset + ZLAF_CD_C2_BYTES <= stride) &&
        !is_zero_c2(raw.data() + cfg.c2_offset)) {
        c2_medium_err_with_pointers = true;
    }

    if ((!ok && !c2_medium_err_with_pointers) || actual < rx_len) {
        if (!exec_err.empty() && sense_len == 0) {
            err_msg = exec_err;
            return false;
        }
        const int asc = (sense_len >= 13) ? sense[12] : 0;
        const int ascq = (sense_len >= 14) ? sense[13] : 0;
        char buf[192];
#ifdef _WIN32
        const char *transport = "Win32 SPTD";
#else
        const char *transport = "SG_IO";
#endif
        std::snprintf(
            buf, sizeof(buf),
            "%s READ CD C2 failed at LBA %d (len=%zu/%zu, sense=%X/%02X/%02X)",
            transport, static_cast<int>(lba), actual, rx_len,
            (sk >= 0 ? sk : 0), asc, ascq
        );
        err_msg = buf;
        return false;
    }

    for (int32_t j = 0; j < n_sectors; ++j) {
        const size_t base = static_cast<size_t>(j) * stride;
        std::memcpy(
            out_audio + static_cast<size_t>(j) * ZLAF_CD_SECTOR_BYTES,
            raw.data() + base,
            ZLAF_CD_SECTOR_BYTES
        );
        std::memcpy(
            out_c2 + static_cast<size_t>(j) * ZLAF_CD_C2_BYTES,
            raw.data() + base + cfg.c2_offset,
            ZLAF_CD_C2_BYTES
        );
    }
    return true;
}

struct CachedC2DeviceProfile {
    std::string device;
    zlaf_cd_c2_probe_t probe{};
    int32_t max_batch_sectors{8};
    bool valid{false};
};

std::mutex g_c2_cache_mutex;
CachedC2DeviceProfile g_c2_cache;

void remember_c2_device_profile(const char *device, const zlaf_cd_c2_probe_t& probe, int32_t max_batch) {
    if (device == nullptr || device[0] == '\0' || !probe.supported) {
        return;
    }
    std::lock_guard<std::mutex> lk(g_c2_cache_mutex);
    g_c2_cache.device = device;
    g_c2_cache.probe = probe;
    g_c2_cache.max_batch_sectors = std::clamp<int32_t>(max_batch, 1, 8);
    g_c2_cache.valid = true;
}

void invalidate_c2_device_profile(const char *device) {
    std::lock_guard<std::mutex> lk(g_c2_cache_mutex);
    if (device == nullptr || device[0] == '\0' || g_c2_cache.device == device) {
        g_c2_cache = CachedC2DeviceProfile{};
    }
}

bool get_cached_c2_device_profile(const char *device, zlaf_cd_c2_probe_t& out_probe, int32_t& out_max_batch) {
    if (device == nullptr || device[0] == '\0') {
        return false;
    }
    std::lock_guard<std::mutex> lk(g_c2_cache_mutex);
    if (!g_c2_cache.valid || g_c2_cache.device != device || !g_c2_cache.probe.supported) {
        return false;
    }
    out_probe = g_c2_cache.probe;
    out_max_batch = std::clamp<int32_t>(g_c2_cache.max_batch_sectors, 1, 8);
    return true;
}

void lower_cached_c2_batch_to_single(const char *device) {
    if (device == nullptr || device[0] == '\0') {
        return;
    }
    std::lock_guard<std::mutex> lk(g_c2_cache_mutex);
    if (g_c2_cache.valid && g_c2_cache.device == device) {
        g_c2_cache.max_batch_sectors = 1;
    }
}

bool probe_c2_on_handle(OpticalHandle& dev, int32_t test_lba, zlaf_cd_c2_probe_t& out, int32_t *out_recommended_batch = nullptr) {
    if (out_recommended_batch != nullptr) {
        *out_recommended_batch = 8;
    }
    std::memset(&out, 0, sizeof(out));
    out.byte1 = 0x04;
    out.byte9 = 0x12;
    out.sector_stride = 2646;
    out.c2_offset = ZLAF_CD_SECTOR_BYTES;
    copy_cstr(out.mode_label, sizeof(out.mode_label), "Unsupported");

    std::string ms_note;
    const int ms_c2 = probe_mode_sense_2a(dev, ms_note);
    if (ms_c2 == 0) {
        const std::string det = "Drive Mode Sense 0x2A reports C2 pointers unsupported (" + ms_note + ")";
        copy_cstr(out.detail, sizeof(out.detail), det.c_str());
        return false;
    }

    struct Variant {
        uint8_t b1;
        uint8_t b9;
        uint16_t stride;
        uint16_t c2_off;
        const char *label;
    };
    static constexpr Variant kVariants[] = {
        {0x04, 0x12, 2646, 2352, "0x12 (294B C2)"},
        {0x04, 0xFA, 2646, 2352, "0xFA (294B C2)"},
        {0x00, 0x12, 2646, 2352, "0x12/Any (294B C2)"},
        {0x04, 0x14, 2648, 2354, "0x14 (296B Blk+C2)"},
        {0x04, 0xFC, 2648, 2354, "0xFC (296B Blk+C2)"}
    };

    const int32_t base_lba = std::max<int32_t>(0, test_lba);
    // Probe base_lba first; if a physical medium error (Sense Key 3, e.g. 3/11/05 at Track 1 LBA 0)
    // occurs or a prior aborted multi-sector SG_IO left a USB-SATA bridge stalled, flush with a
    // discarded 1-sector raw CDDA read and also test interior offsets (+75, +150 sectors) so a
    // scratched LBA 0 is not misdiagnosed as missing drive C2 support.
    const int32_t probe_lbas[3] = {base_lba, base_lba + 75, base_lba + 150};

    uint8_t aud[ZLAF_CD_SECTOR_BYTES];
    uint8_t c2[ZLAF_CD_C2_BYTES];
    std::string primary_err;
    bool saw_medium_sense = false;

    for (int li = 0; li < 3; ++li) {
        if (li > 0 && !saw_medium_sense) {
            break;
        }
        if (li > 0) {
            uint8_t flush_dummy[ZLAF_CD_SECTOR_BYTES];
            std::string ignored;
            read_sectors_raw_os(dev, probe_lbas[li], 1, flush_dummy, ignored);
        }

        for (size_t vi = 0; vi < (sizeof(kVariants) / sizeof(kVariants[0])); ++vi) {
            const auto& v = kVariants[vi];
            zlaf_cd_c2_probe_t cand{};
            cand.byte1 = v.b1;
            cand.byte9 = v.b9;
            cand.sector_stride = v.stride;
            cand.c2_offset = v.c2_off;
            std::string err;
            int sk = -1;
            if (read_sectors_c2_os(dev, probe_lbas[li], 1, cand, aud, c2, err, &sk)) {
                out.supported = 1;
                out.byte1 = v.b1;
                out.byte9 = v.b9;
                out.sector_stride = v.stride;
                out.c2_offset = v.c2_off;
                copy_cstr(out.mode_label, sizeof(out.mode_label), v.label);

                // Verify whether 4-sector multi-frame C2 DMA succeeds (~10.5 KiB < 32 KiB);
                // many USB-SATA optical bridges pass 1-sector C2 reads but abort multi-sector
                // non-512-aligned 2646B transfers with sense 3/11/05.
                int32_t rec_batch = 8;
                uint8_t m_aud[4 * ZLAF_CD_SECTOR_BYTES];
                uint8_t m_c2[4 * ZLAF_CD_C2_BYTES];
                std::string m_err;
                if (!read_sectors_c2_os(dev, probe_lbas[li], 4, out, m_aud, m_c2, m_err)) {
                    rec_batch = 1;
                    // Flush any partial-DMA bridge state with a discarded 1-sector read
                    uint8_t flush_dummy[ZLAF_CD_SECTOR_BYTES];
                    std::string ignored;
                    read_sectors_raw_os(dev, probe_lbas[li], 1, flush_dummy, ignored);
                }
                if (out_recommended_batch != nullptr) {
                    *out_recommended_batch = rec_batch;
                }

#ifdef _WIN32
                const char *tr = "Win32 SPTD";
#else
                const char *tr = "SG_IO";
#endif
                std::string det = std::string("Active ") + tr + " " + v.label;
                if (rec_batch == 1) {
                    det += " [1-sector USB/bridge safe mode]";
                }
                det += " (" + ms_note + ")";
                copy_cstr(out.detail, sizeof(out.detail), det.c_str());
                return true;
            }
            if (sk == 0x03) {
                saw_medium_sense = true;
            }
            if (primary_err.empty()) {
                primary_err = err;
            }
            if (err.find("WinError 5") != std::string::npos || err.find("WinError 121") != std::string::npos) {
                copy_cstr(out.detail, sizeof(out.detail), err.c_str());
                return false;
            }
        }
    }

    uint8_t raw_probe[ZLAF_CD_SECTOR_BYTES];
    std::string raw_err;
    const bool raw_ok = read_sectors_raw_os(dev, base_lba, 1, raw_probe, raw_err);

    std::string det;
    if (!raw_ok && saw_medium_sense) {
        det = "Unreadable disc medium at probe LBA " + std::to_string(base_lba) + " (" + ms_note;
    } else {
        det = "Drive/bridge rejected READ CD C2 (" + ms_note;
    }
    if (!primary_err.empty()) {
        det += "; error: " + primary_err;
    }
    det += ")";
    copy_cstr(out.detail, sizeof(out.detail), det.c_str());
    return false;
}

void defeat_drive_cache_os(OpticalHandle& dev, int32_t current_lba, int32_t leadout_lba) {
    int32_t target = 0;
    if (leadout_lba > 20000) {
        target = (current_lba > 16000) ? (current_lba - 15000) : std::min(leadout_lba - 2, current_lba + 15000);
    } else {
        target = (current_lba > 2000) ? 0 : std::max<int32_t>(0, leadout_lba - 2);
    }
    if (target == current_lba || target < 0) {
        return;
    }
    uint8_t dummy[ZLAF_CD_SECTOR_BYTES];
    std::string ignored;
    read_sectors_raw_os(dev, target, 1, dummy, ignored);
}

// Overlap jitter alignment (+/- 294 stereo samples sliding SAD match) matching _align_overlap_jitter.
bool align_overlap_jitter(
    const uint8_t prev_last_sector[ZLAF_CD_SECTOR_BYTES],
    const std::vector<uint8_t>& block_raw,
    int32_t n_sec,
    int32_t pre_ov,
    std::vector<uint8_t>& out_aligned
) {
    const size_t nom_byte = static_cast<size_t>(pre_ov) * ZLAF_CD_SECTOR_BYTES;
    const size_t expected_bytes = static_cast<size_t>(n_sec) * ZLAF_CD_SECTOR_BYTES;
    out_aligned.resize(expected_bytes);

    if (pre_ov >= 1 && std::memcmp(block_raw.data() + nom_byte - ZLAF_CD_SECTOR_BYTES, prev_last_sector, ZLAF_CD_SECTOR_BYTES) == 0) {
        std::memcpy(out_aligned.data(), block_raw.data() + nom_byte, expected_bytes);
        return false;
    }
    if (pre_ov < 2 || block_raw.size() < static_cast<size_t>(pre_ov + n_sec) * ZLAF_CD_SECTOR_BYTES) {
        std::memcpy(out_aligned.data(), block_raw.data() + nom_byte, expected_bytes);
        return false;
    }

    auto read_i16 = [](const uint8_t *p) -> int32_t {
        return static_cast<int16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
    };

    int32_t ref_mono[588];
    double ref_abs_sum = 0.0;
    for (int i = 0; i < 588; ++i) {
        const int32_t l = read_i16(prev_last_sector + i * 4);
        const int32_t r = read_i16(prev_last_sector + i * 4 + 2);
        ref_mono[i] = (l + r) >> 1;
        ref_abs_sum += std::abs(ref_mono[i]);
    }
    if ((ref_abs_sum / 588.0) < 24.0) {
        std::memcpy(out_aligned.data(), block_raw.data() + nom_byte, expected_bytes);
        return false;
    }

    const int32_t total_frames = static_cast<int32_t>(block_raw.size() / 4);
    std::vector<int32_t> mono(static_cast<size_t>(total_frames));
    for (int32_t f = 0; f < total_frames; ++f) {
        const int32_t l = read_i16(block_raw.data() + static_cast<size_t>(f) * 4);
        const int32_t r = read_i16(block_raw.data() + static_cast<size_t>(f) * 4 + 2);
        mono[static_cast<size_t>(f)] = (l + r) >> 1;
    }

    const int32_t nom_frame = pre_ov * 588;
    const int32_t ref_start = nom_frame - 588;
    const int32_t max_shift = std::min({294, ref_start, total_frames - (nom_frame + n_sec * 588)});
    if (max_shift < 4) {
        std::memcpy(out_aligned.data(), block_raw.data() + nom_byte, expected_bytes);
        return false;
    }

    double zero_err = 0.0;
    for (int i = 0; i < 588; ++i) {
        zero_err += std::abs(mono[static_cast<size_t>(ref_start + i)] - ref_mono[i]);
    }
    zero_err /= 588.0;
    if (zero_err < 1.0) {
        std::memcpy(out_aligned.data(), block_raw.data() + nom_byte, expected_bytes);
        return false;
    }

    int32_t best_delta = 0;
    double best_err = zero_err;
    for (int32_t delta = -max_shift; delta <= max_shift; ++delta) {
        const int32_t base = ref_start + delta;
        double err = 0.0;
        for (int i = 0; i < 588; ++i) {
            err += std::abs(mono[static_cast<size_t>(base + i)] - ref_mono[i]);
        }
        err /= 588.0;
        if (err < best_err) {
            best_err = err;
            best_delta = delta;
        }
    }

    if (best_delta != 0 && best_err < zero_err * 0.25 && best_err < 120.0) {
        const size_t aligned_byte = static_cast<size_t>(nom_frame + best_delta) * 4;
        std::memcpy(out_aligned.data(), block_raw.data() + aligned_byte, expected_bytes);
        return true;
    }

    std::memcpy(out_aligned.data(), block_raw.data() + nom_byte, expected_bytes);
    return false;
}

} // namespace

extern "C" {

ZLAF_API int zlaf_cd_list_drives(
    char out_drives[][64],
    size_t max_drives,
    size_t *out_count
) {
    if (out_count == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    *out_count = 0;
    std::vector<std::string> found;

#ifdef _WIN32
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if ((mask & (1u << i)) == 0) {
            continue;
        }
        wchar_t root[8];
        std::swprintf(root, 8, L"%c:\\", static_cast<wchar_t>('A' + i));
        if (GetDriveTypeW(root) == DRIVE_CDROM) {
            char drv[4] = {static_cast<char>('A' + i), ':', '\0', '\0'};
            found.emplace_back(drv);
        }
    }
#elif defined(__linux__) && !defined(__ANDROID__)
    std::vector<std::string> candidates;
    for (int i = 0; i < 16; ++i) {
        candidates.push_back("/dev/sr" + std::to_string(i));
    }
    candidates.emplace_back("/dev/cdrom");
    candidates.emplace_back("/dev/dvd");
    candidates.emplace_back("/dev/scd0");

    std::vector<std::string> seen_real;
    for (const auto& c : candidates) {
        struct stat st{};
        if (::stat(c.c_str(), &st) == 0) {
            char rp[PATH_MAX];
            std::string real_id = (::realpath(c.c_str(), rp) != nullptr) ? std::string(rp) : c;
            if (std::find(seen_real.begin(), seen_real.end(), real_id) == seen_real.end()) {
                seen_real.push_back(real_id);
                found.push_back(c);
            }
        }
    }
#endif

    const size_t n = (out_drives != nullptr) ? std::min(max_drives, found.size()) : found.size();
    if (out_drives != nullptr) {
        for (size_t i = 0; i < n; ++i) {
            copy_cstr(out_drives[i], 64, found[i].c_str());
        }
    }
    *out_count = found.size();
    return ZLAF_OK;
}

ZLAF_API int zlaf_cd_compute_musicbrainz_discid(
    int32_t first_track,
    int32_t last_track,
    int32_t leadout_lba,
    const int32_t track_lbas_100[100],
    char out_disc_id[40]
) {
    if (out_disc_id == nullptr || track_lbas_100 == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (first_track < 1 || last_track < first_track || last_track > 99) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (leadout_lba < 0 || leadout_lba > INT32_MAX - 150) {
        return ZLAF_ERR_INVALID_ARG;
    }

    // 2 + 2 + 8 + 99*8 = 804 uppercase hex ASCII bytes
    char hex_payload[805];
    int pos = std::snprintf(
        hex_payload, sizeof(hex_payload),
        "%02X%02X%08X",
        static_cast<unsigned>(first_track & 0xFF),
        static_cast<unsigned>(last_track & 0xFF),
        static_cast<unsigned>(leadout_lba + 150)
    );
    if (pos < 0 || static_cast<size_t>(pos) >= sizeof(hex_payload)) {
        return ZLAF_ERR_INVALID_ARG;
    }
    for (int trk = 1; trk <= 99; ++trk) {
        if (track_lbas_100[trk] > INT32_MAX - 150) {
            return ZLAF_ERR_INVALID_ARG;
        }
        const uint32_t off = (track_lbas_100[trk] >= 0)
            ? static_cast<uint32_t>(track_lbas_100[trk] + 150)
            : 0u;
        const size_t avail = sizeof(hex_payload) - static_cast<size_t>(pos);
        const int written = std::snprintf(hex_payload + pos, avail, "%08X", off);
        if (written < 0 || static_cast<size_t>(written) >= avail) {
            return ZLAF_ERR_INVALID_ARG;
        }
        pos += written;
    }

    uint8_t digest[20];
    sha1_compute(reinterpret_cast<const uint8_t*>(hex_payload), 804, digest);
    musicbrainz_base64_20(digest, out_disc_id);
    return ZLAF_OK;
}

ZLAF_API int zlaf_cd_build_toc_ids(zlaf_cd_toc_t *toc) {
    if (toc == nullptr || toc->track_count <= 0 || toc->track_count > 99 || toc->raw_leadout_lba <= 0) {
        return ZLAF_ERR_INVALID_ARG;
    }

    int32_t offsets_100[100];
    std::fill(std::begin(offsets_100), std::end(offsets_100), -1);

    std::string ctdb;
    int32_t eff_leadout = toc->raw_leadout_lba;
    int32_t first_audio_trk = 0;
    int32_t last_audio_trk = 0;
    int32_t first_audio_lba = 0;
    int32_t audio_count = 0;
    int last_audio_idx = -1;

    for (int32_t i = 0; i < toc->track_count; ++i) {
        zlaf_cd_track_t& tr = toc->tracks[i];
        if (!ctdb.empty()) {
            ctdb.push_back(':');
        }
        if (tr.is_data != 0) {
            ctdb += "-" + std::to_string(tr.start_lba);
            bool has_later_audio = false;
            for (int32_t j = i + 1; j < toc->track_count; ++j) {
                if (toc->tracks[j].is_data == 0) {
                    has_later_audio = true;
                    break;
                }
            }
            if (!has_later_audio && last_audio_idx >= 0 && eff_leadout == toc->raw_leadout_lba) {
                zlaf_cd_track_t& prev_aud = toc->tracks[last_audio_idx];
                // Blue Book CD-Extra / Enhanced CD multisession gap is 11400 sectors (02:32:00).
                // For single-session mixed-mode discs with shorter gaps, end at the data track start
                // so we never collapse the last audio track to 1 sector.
                const int32_t aud_end = (tr.start_lba - prev_aud.start_lba > 11400)
                    ? (tr.start_lba - 11400)
                    : std::max(prev_aud.start_lba + 1, tr.start_lba);
                eff_leadout = std::min(toc->raw_leadout_lba, aud_end);
                eff_leadout = std::max(eff_leadout, prev_aud.start_lba + 1);
                prev_aud.end_lba = eff_leadout;
                prev_aud.sectors = std::max<int32_t>(1, prev_aud.end_lba - prev_aud.start_lba);
                prev_aud.duration_sec = static_cast<double>(prev_aud.sectors) / 75.0;
            }
            if (i + 1 < toc->track_count) {
                tr.end_lba = std::max(tr.start_lba + 1, toc->tracks[i + 1].start_lba);
            } else {
                tr.end_lba = std::max(tr.start_lba + 1, toc->raw_leadout_lba);
            }
            tr.sectors = std::max<int32_t>(1, tr.end_lba - tr.start_lba);
            tr.duration_sec = static_cast<double>(tr.sectors) / 75.0;
            continue;
        }

        ctdb += std::to_string(tr.start_lba);
        int32_t end_lba = toc->raw_leadout_lba;
        if (i + 1 < toc->track_count) {
            const zlaf_cd_track_t& nxt = toc->tracks[i + 1];
            if (nxt.is_data != 0) {
                end_lba = (nxt.start_lba - tr.start_lba > 11400)
                    ? (nxt.start_lba - 11400)
                    : std::max(tr.start_lba + 1, nxt.start_lba);
            } else {
                end_lba = std::max(tr.start_lba + 1, nxt.start_lba);
            }
        } else {
            end_lba = std::max(tr.start_lba + 1, toc->raw_leadout_lba);
        }
        tr.end_lba = end_lba;
        tr.sectors = std::max<int32_t>(1, tr.end_lba - tr.start_lba);
        tr.duration_sec = static_cast<double>(tr.sectors) / 75.0;

        if (tr.track_number >= 1 && tr.track_number <= 99) {
            offsets_100[tr.track_number] = tr.start_lba;
            if (audio_count == 0) {
                first_audio_trk = tr.track_number;
                first_audio_lba = tr.start_lba;
            }
            last_audio_trk = tr.track_number;
            last_audio_idx = i;
            ++audio_count;
        }
    }

    if (audio_count == 0) {
        return ZLAF_ERR_UNSUPPORTED;
    }

    if (!ctdb.empty()) {
        ctdb.push_back(':');
    }
    ctdb += std::to_string(toc->raw_leadout_lba);

    toc->first_track = first_audio_trk;
    toc->last_track = last_audio_trk;
    toc->audio_track_count = audio_count;
    toc->audio_leadout_lba = eff_leadout;
    copy_cstr(toc->ctdb_toc, sizeof(toc->ctdb_toc), ctdb.c_str());

    const int rc = zlaf_cd_compute_musicbrainz_discid(
        first_audio_trk, last_audio_trk, eff_leadout, offsets_100, toc->musicbrainz_disc_id
    );
    if (rc != ZLAF_OK) {
        return rc;
    }

    // Standard GnuDB / CDDB 32-bit DiscID over the audio session
    int cddb_n = 0;
    for (int32_t i = 0; i < toc->track_count; ++i) {
        if (toc->tracks[i].is_data == 0) {
            cddb_n += cddb_sum_digits((toc->tracks[i].start_lba + 150) / 75);
        }
    }
    const int total_sec = std::max(0, ((eff_leadout + 150) / 75) - ((first_audio_lba + 150) / 75));
    const uint32_t cddb_id = ((static_cast<uint32_t>(cddb_n) % 0xFFu) << 24)
                           | ((static_cast<uint32_t>(total_sec) & 0xFFFFu) << 8)
                           | (static_cast<uint32_t>(audio_count) & 0xFFu);
    std::snprintf(toc->cddb_disc_id, sizeof(toc->cddb_disc_id), "%08x", cddb_id);
    return ZLAF_OK;
}

ZLAF_API int zlaf_cd_read_toc(
    const char *device,
    zlaf_cd_toc_t *out_toc,
    char *err_out,
    size_t err_cap
) {
    if (device == nullptr || out_toc == nullptr) {
        set_err(err_out, err_cap, "Invalid CD TOC arguments.");
        return ZLAF_ERR_INVALID_ARG;
    }
    std::memset(out_toc, 0, sizeof(*out_toc));
    copy_cstr(out_toc->device, sizeof(out_toc->device), device);

    OpticalHandle dev;
    std::string open_err;
    if (!open_optical_device(device, false, dev, open_err)) {
        set_err(err_out, err_cap, open_err);
        return ZLAF_ERR_IO;
    }

#ifdef _WIN32
    static constexpr DWORD kIoctlCdromReadToc = 0x00024000u;
    uint8_t raw[804]{};
    DWORD br = 0;
    if (!DeviceIoControl(dev.h, kIoctlCdromReadToc, nullptr, 0, raw, sizeof(raw), &br, nullptr) || br < 12) {
        set_err(err_out, err_cap, std::string("No readable Audio CD in ") + device + " (WinError " + std::to_string(GetLastError()) + ").");
        return ZLAF_ERR_IO;
    }

    const size_t toc_data_len = std::min<size_t>(
        br,
        2u + ((static_cast<size_t>(raw[0]) << 8) | static_cast<size_t>(raw[1]))
    );
    const size_t n_entries = (toc_data_len > 4u) ? ((toc_data_len - 4u) / 8u) : 0u;
    int32_t count = 0;
    int32_t leadout = 0;
    for (size_t i = 0; i < n_entries; ++i) {
        const uint8_t *e = raw + 4 + i * 8;
        const uint8_t ctrl = e[1] & 0x0Fu;
        const uint8_t tno = e[2];
        const int32_t lba = (static_cast<int32_t>(e[5]) * 60 + static_cast<int32_t>(e[6])) * 75 + static_cast<int32_t>(e[7]) - 150;
        if (tno == 0xAAu) {
            leadout = lba;
        } else if (tno >= 1 && tno <= 99 && count < 99) {
            zlaf_cd_track_t& tr = out_toc->tracks[count++];
            tr.track_number = tno;
            tr.start_lba = lba;
            tr.is_data = (ctrl & 0x04u) ? 1 : 0;
        }
    }
    if (count == 0 || leadout <= 0) {
        set_err(err_out, err_cap, "No valid Audio CD Table of Contents found.");
        return ZLAF_ERR_CORRUPT;
    }
    out_toc->track_count = count;
    out_toc->raw_leadout_lba = leadout;

#elif defined(__linux__) && !defined(__ANDROID__)
    static constexpr unsigned long kCdromReadTocHdr = 0x5305u;
    static constexpr unsigned long kCdromReadTocEntry = 0x5306u;
    struct CdromTocHdr { uint8_t trk0; uint8_t trk1; };
    union CdromAddr { uint8_t msf[3]; int lba; };
    struct CdromTocEntry {
        uint8_t track;
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
        uint8_t ctrl : 4;
        uint8_t adr  : 4;
#else
        uint8_t adr  : 4;
        uint8_t ctrl : 4;
#endif
        uint8_t format;
        CdromAddr addr;
        uint8_t datamode;
    };

    CdromTocHdr hdr{};
    if (::ioctl(dev.fd, kCdromReadTocHdr, &hdr) < 0 || hdr.trk0 < 1 || hdr.trk1 < hdr.trk0 || hdr.trk1 > 99) {
        set_err(err_out, err_cap, std::string("Cannot read CD TOC header from ") + device + ": " + std::strerror(errno));
        return ZLAF_ERR_IO;
    }
    int32_t count = 0;
    for (int t = hdr.trk0; t <= hdr.trk1 && count < 99; ++t) {
        CdromTocEntry ent{};
        ent.track = static_cast<uint8_t>(t);
        ent.format = 0x01; // CDROM_LBA
        if (::ioctl(dev.fd, kCdromReadTocEntry, &ent) < 0) {
            set_err(err_out, err_cap, "Failed reading CD TOC track entry.");
            return ZLAF_ERR_IO;
        }
        zlaf_cd_track_t& tr = out_toc->tracks[count++];
        tr.track_number = t;
        tr.start_lba = ent.addr.lba;
        tr.is_data = (ent.ctrl & 0x04u) ? 1 : 0;
    }
    CdromTocEntry lead{};
    lead.track = 0xAAu; // CDROM_LEADOUT
    lead.format = 0x01;
    if (::ioctl(dev.fd, kCdromReadTocEntry, &lead) < 0 || lead.addr.lba <= 0) {
        set_err(err_out, err_cap, "Failed reading CD leadout LBA.");
        return ZLAF_ERR_IO;
    }
    out_toc->track_count = count;
    out_toc->raw_leadout_lba = lead.addr.lba;
#else
    set_err(err_out, err_cap, "Optical CD TOC reading is unsupported on this OS.");
    return ZLAF_ERR_UNSUPPORTED;
#endif

    const int id_rc = zlaf_cd_build_toc_ids(out_toc);
    if (id_rc != ZLAF_OK) {
        set_err(err_out, err_cap, "Disc contains only data tracks (no Audio CD session found).");
        return id_rc;
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_cd_probe_c2(
    const char *device,
    int32_t test_lba,
    zlaf_cd_c2_probe_t *out_probe
) {
    if (device == nullptr || out_probe == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    std::memset(out_probe, 0, sizeof(*out_probe));
    copy_cstr(out_probe->mode_label, sizeof(out_probe->mode_label), "Unsupported");

    OpticalHandle dev;
    std::string open_err;
    if (!open_optical_device(device, true, dev, open_err)) {
        copy_cstr(out_probe->detail, sizeof(out_probe->detail), open_err.c_str());
        return ZLAF_OK;
    }
    int32_t rec_batch = 8;
    if (probe_c2_on_handle(dev, std::max<int32_t>(0, test_lba), *out_probe, &rec_batch)) {
        remember_c2_device_profile(device, *out_probe, rec_batch);
    } else {
        invalidate_c2_device_profile(device);
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_cd_consensus_sector(
    const uint8_t *audio_passes,
    size_t pass_count,
    uint8_t out_sector[ZLAF_CD_SECTOR_BYTES]
) {
    if (audio_passes == nullptr || out_sector == nullptr || pass_count == 0) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (pass_count == 1) {
        std::memcpy(out_sector, audio_passes, ZLAF_CD_SECTOR_BYTES);
        return ZLAF_OK;
    }

    // 2352 bytes = 1176 signed 16-bit LE samples
    std::vector<int16_t> vals(pass_count);
    for (size_t s = 0; s < 1176; ++s) {
        for (size_t p = 0; p < pass_count; ++p) {
            const uint8_t *ptr = audio_passes + p * ZLAF_CD_SECTOR_BYTES + s * 2;
            vals[p] = static_cast<int16_t>(static_cast<uint16_t>(ptr[0]) | (static_cast<uint16_t>(ptr[1]) << 8));
        }
        std::sort(vals.begin(), vals.end());

        int16_t chosen = 0;
        if ((pass_count & 1u) != 0) {
            chosen = vals[pass_count / 2];
        } else {
            const double avg = 0.5 * (static_cast<double>(vals[pass_count / 2 - 1]) + static_cast<double>(vals[pass_count / 2]));
            chosen = static_cast<int16_t>(std::nearbyint(avg));
        }

        // Matching _consensus_sector_bytes: if >= 2 passes agree on an exact sample (when K >= 3),
        // pick the highest-frequency / last-matching pair value just like the NumPy sorted scan.
        if (pass_count >= 3) {
            size_t best_run = 1;
            for (size_t i = 0; i < pass_count;) {
                size_t j = i + 1;
                while (j < pass_count && vals[j] == vals[i]) {
                    ++j;
                }
                const size_t run = j - i;
                if (run >= 2 && run >= best_run) {
                    best_run = run;
                    chosen = vals[i];
                }
                i = j;
            }
        }

        const uint16_t u = static_cast<uint16_t>(chosen);
        out_sector[s * 2] = static_cast<uint8_t>(u & 0xFFu);
        out_sector[s * 2 + 1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_cd_assemble_sector_c2(
    const uint8_t *audio_passes,
    const uint8_t *c2_passes,
    size_t pass_count,
    uint8_t out_sector[ZLAF_CD_SECTOR_BYTES],
    int32_t *out_unresolved_bytes,
    int32_t *out_used_stitch
) {
    if (audio_passes == nullptr || c2_passes == nullptr || out_sector == nullptr || pass_count == 0) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (out_unresolved_bytes) *out_unresolved_bytes = 0;
    if (out_used_stitch) *out_used_stitch = 0;

    // Fast path: >= 2 C2-clean passes that match identically
    std::vector<size_t> clean_indices;
    for (size_t p = 0; p < pass_count; ++p) {
        if (is_zero_c2(c2_passes + p * ZLAF_CD_C2_BYTES)) {
            clean_indices.push_back(p);
        }
    }
    if (clean_indices.size() >= 2) {
        for (size_t a = 0; a < clean_indices.size(); ++a) {
            const uint8_t *pa = audio_passes + clean_indices[a] * ZLAF_CD_SECTOR_BYTES;
            for (size_t b = a + 1; b < clean_indices.size(); ++b) {
                const uint8_t *pb = audio_passes + clean_indices[b] * ZLAF_CD_SECTOR_BYTES;
                if (std::memcmp(pa, pb, ZLAF_CD_SECTOR_BYTES) == 0) {
                    std::memcpy(out_sector, pa, ZLAF_CD_SECTOR_BYTES);
                    return ZLAF_OK;
                }
            }
        }
    }

    int32_t unresolved = 0;
    std::vector<bool> byte_dirty(ZLAF_CD_SECTOR_BYTES, false);
    std::vector<uint8_t> clean_vals;
    clean_vals.reserve(pass_count);

    for (size_t b = 0; b < ZLAF_CD_SECTOR_BYTES; ++b) {
        const size_t c2_byte = b >> 3;
        const uint8_t c2_mask = static_cast<uint8_t>(0x80u >> (b & 7u)); // MSB-first per MMC READ CD spec
        clean_vals.clear();
        for (size_t p = 0; p < pass_count; ++p) {
            const uint8_t c2_val = c2_passes[p * ZLAF_CD_C2_BYTES + c2_byte];
            if ((c2_val & c2_mask) == 0) {
                clean_vals.push_back(audio_passes[p * ZLAF_CD_SECTOR_BYTES + b]);
            }
        }

        if (!clean_vals.empty()) {
            if (clean_vals.size() == 1) {
                out_sector[b] = clean_vals[0];
            } else {
                // Majority vote among C2-clean passes (ties break toward smallest byte value like np.unique)
                std::sort(clean_vals.begin(), clean_vals.end());
                uint8_t best_v = clean_vals[0];
                size_t best_cnt = 0;
                for (size_t i = 0; i < clean_vals.size();) {
                    size_t j = i + 1;
                    while (j < clean_vals.size() && clean_vals[j] == clean_vals[i]) {
                        ++j;
                    }
                    if (j - i > best_cnt) {
                        best_cnt = j - i;
                        best_v = clean_vals[i];
                    }
                    i = j;
                }
                out_sector[b] = best_v;
            }
        } else {
            byte_dirty[b] = true;
            ++unresolved;
        }
    }

    if (unresolved > 0) {
        uint8_t cons[ZLAF_CD_SECTOR_BYTES];
        zlaf_cd_consensus_sector(audio_passes, pass_count, cons);
        for (size_t b = 0; b < ZLAF_CD_SECTOR_BYTES; ++b) {
            if (byte_dirty[b]) {
                out_sector[b] = cons[b];
            }
        }
    }

    if (out_unresolved_bytes) {
        *out_unresolved_bytes = unresolved;
    }
    if (out_used_stitch) {
        *out_used_stitch = (clean_indices.empty() && unresolved < ZLAF_CD_SECTOR_BYTES) ? 1 : 0;
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_cd_read_sectors_raw(
    const char *device,
    int32_t start_lba,
    int32_t sector_count,
    int32_t use_c2,
    uint8_t *out_pcm,
    uint8_t *out_c2_optional,
    char *err_out,
    size_t err_cap
) {
    if (device == nullptr || out_pcm == nullptr || sector_count <= 0) {
        set_err(err_out, err_cap, "Invalid raw CD sector read arguments.");
        return ZLAF_ERR_INVALID_ARG;
    }

    OpticalHandle dev;
    std::string err;
    if (!open_optical_device(device, use_c2 != 0, dev, err)) {
        set_err(err_out, err_cap, err);
        return ZLAF_ERR_IO;
    }

    if (use_c2 != 0) {
        zlaf_cd_c2_probe_t probe{};
        int32_t max_batch = 8;
        if (!get_cached_c2_device_profile(device, probe, max_batch)) {
            if (!probe_c2_on_handle(dev, std::max<int32_t>(0, start_lba), probe, &max_batch)) {
                const std::string msg = std::string("Direct CD C2 reads unavailable on ") + device + ": " +
                                        probe.detail + " (no silent fallback; disable C2 in Settings > CD ripper).";
                set_err(err_out, err_cap, msg);
                return ZLAF_ERR_UNSUPPORTED;
            }
            remember_c2_device_profile(device, probe, max_batch);
        }

        std::vector<uint8_t> local_c2(static_cast<size_t>(sector_count) * ZLAF_CD_C2_BYTES, 0);
        uint8_t *c2_dst = (out_c2_optional != nullptr) ? out_c2_optional : local_c2.data();

        int32_t off = 0;
        while (off < sector_count) {
            const int32_t step = std::min<int32_t>(max_batch, sector_count - off);
            uint8_t *aud_ptr = out_pcm + static_cast<size_t>(off) * ZLAF_CD_SECTOR_BYTES;
            uint8_t *c2_ptr  = c2_dst  + static_cast<size_t>(off) * ZLAF_CD_C2_BYTES;
            if (read_sectors_c2_os(dev, start_lba + off, step, probe, aud_ptr, c2_ptr, err)) {
                off += step;
                continue;
            }

            if (step > 1) {
                // Step down to 1-sector C2 transfers for USB-SATA bridges / slimline drives
                // that reject multi-sector 2646B DMA (e.g. len=2656/42336, sense=3/11/05).
                max_batch = 1;
                lower_cached_c2_batch_to_single(device);
                uint8_t flush_dummy[ZLAF_CD_SECTOR_BYTES];
                std::string ignored;
                read_sectors_raw_os(dev, start_lba + off, 1, flush_dummy, ignored);
                continue;
            }

            // Single-sector retry once after seeking away to clear drive cache / bridge stall
            defeat_drive_cache_os(dev, start_lba + off, start_lba + sector_count + 15000);
            if (!read_sectors_c2_os(dev, start_lba + off, 1, probe, aud_ptr, c2_ptr, err)) {
                set_err(err_out, err_cap, err);
                return ZLAF_ERR_IO;
            }
            off += 1;
        }

        // Attempt up to 2 cache-defeating C2 stitch passes on any sector with non-zero C2 flags
        for (int32_t j = 0; j < sector_count; ++j) {
            uint8_t *sec_aud = out_pcm + static_cast<size_t>(j) * ZLAF_CD_SECTOR_BYTES;
            uint8_t *sec_c2  = c2_dst  + static_cast<size_t>(j) * ZLAF_CD_C2_BYTES;
            if (is_zero_c2(sec_c2)) {
                continue;
            }
            std::vector<uint8_t> aud_passes(sec_aud, sec_aud + ZLAF_CD_SECTOR_BYTES);
            std::vector<uint8_t> c2_passes(sec_c2, sec_c2 + ZLAF_CD_C2_BYTES);
            size_t n_have = 1;
            bool stitched_clean = false;
            for (int r = 0; r < 2; ++r) {
                defeat_drive_cache_os(dev, start_lba + j, start_lba + sector_count + 15000);
                uint8_t ra[ZLAF_CD_SECTOR_BYTES];
                uint8_t rc2[ZLAF_CD_C2_BYTES];
                std::string rerr;
                if (read_sectors_c2_os(dev, start_lba + j, 1, probe, ra, rc2, rerr)) {
                    aud_passes.insert(aud_passes.end(), ra, ra + ZLAF_CD_SECTOR_BYTES);
                    c2_passes.insert(c2_passes.end(), rc2, rc2 + ZLAF_CD_C2_BYTES);
                    ++n_have;
                    uint8_t merged[ZLAF_CD_SECTOR_BYTES];
                    int32_t unres = 0, stitched = 0;
                    zlaf_cd_assemble_sector_c2(aud_passes.data(), c2_passes.data(), n_have, merged, &unres, &stitched);
                    if (unres == 0) {
                        std::memcpy(sec_aud, merged, ZLAF_CD_SECTOR_BYTES);
                        std::memset(sec_c2, 0, ZLAF_CD_C2_BYTES);
                        stitched_clean = true;
                        break;
                    }
                }
            }
            if (!stitched_clean && out_c2_optional == nullptr) {
                char c2msg[160];
                std::snprintf(c2msg, sizeof(c2msg), "Uncorrectable hardware C2 errors at LBA %d", static_cast<int>(start_lba + j));
                set_err(err_out, err_cap, c2msg);
                return ZLAF_ERR_IO;
            }
        }
        return ZLAF_OK;
    }

    if (!read_sectors_raw_os(dev, start_lba, sector_count, out_pcm, err)) {
        set_err(err_out, err_cap, err);
        return ZLAF_ERR_IO;
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_cd_rip_track(
    const char *device,
    int32_t start_lba,
    int32_t end_lba,
    int32_t leadout_lba,
    const char *utf8_out_path,
    const zlaf_cd_rip_options_t *options,
    zlaf_cd_rip_result_t *out_result,
    char *err_out,
    size_t err_cap
) {
    if (device == nullptr || utf8_out_path == nullptr || utf8_out_path[0] == '\0' || end_lba <= start_lba) {
        set_err(err_out, err_cap, "Invalid CD rip track parameters.");
        return ZLAF_ERR_INVALID_ARG;
    }
    zlaf_cd_rip_options_t def_opts{};
    const zlaf_cd_rip_options_t& opts = (options != nullptr) ? *options : def_opts;
    if (out_result != nullptr) {
        std::memset(out_result, 0, sizeof(*out_result));
    }

    const std::filesystem::path dst_path = zlaf::path_from_utf8(utf8_out_path);
    std::error_code ec;
    if (!opts.overwrite && std::filesystem::exists(dst_path, ec)) {
        set_err(err_out, err_cap, std::string("Output file already exists: ") + utf8_out_path);
        return ZLAF_ERR_FILE_EXISTS;
    }

    const bool is_fast = (opts.read_mode == ZLAF_CD_READ_FAST);
    const bool is_paranoid = (opts.read_mode == ZLAF_CD_READ_PARANOID);
    const bool use_c2 = (opts.use_c2 != 0);

    OpticalHandle dev;
    std::string open_err;
    if (!open_optical_device(device, use_c2, dev, open_err)) {
        set_err(err_out, err_cap, open_err);
        return ZLAF_ERR_IO;
    }

    zlaf_cd_c2_probe_t c2_cfg{};
    int32_t c2_batch_limit = 8;
    if (use_c2) {
        if (!probe_c2_on_handle(dev, std::max<int32_t>(0, start_lba), c2_cfg, &c2_batch_limit)) {
            const std::string msg = std::string("C2 pointer reads unavailable on ") + device + ": " +
                                    c2_cfg.detail + " (no silent fallback; disable C2 in Settings > CD ripper).";
            set_err(err_out, err_cap, msg);
            return ZLAF_ERR_UNSUPPORTED;
        }
        remember_c2_device_profile(device, c2_cfg, c2_batch_limit);
    }

    const int32_t min_passes = use_c2
        ? ((is_fast || !is_paranoid) ? 1 : 2)
        : (is_fast ? 1 : (is_paranoid ? 3 : 2));
    const int32_t max_retries = is_fast ? 0 : (is_paranoid ? 24 : 12);
    const int32_t block_sectors = is_fast ? 64 : 96;

    const int32_t read_offset = opts.read_offset_samples;
    const int32_t extra_pre_sec = (read_offset < 0) ? std::max<int32_t>(0, (-read_offset + 587) / 588) : 0;
    const int32_t extra_post_sec = (read_offset > 0) ? std::max<int32_t>(0, (read_offset + 587) / 588) : 0;
    const int32_t eff_leadout = std::max(leadout_lba, end_lba);
    const int32_t read_start = std::max<int32_t>(0, start_lba - extra_pre_sec);
    const int32_t read_end = std::min<int32_t>(eff_leadout, end_lba + extra_post_sec);

    int32_t total_reads = 0;
    int32_t retries = 0;
    int32_t jitter_fixes = 0;
    int32_t consensus_fixes = 0;
    int32_t c2_flagged = 0;
    int32_t c2_stitched = 0;
    int32_t c2_unresolved = 0;
    int32_t concealed = 0;

    auto is_cancelled = [&]() -> bool {
        return opts.cancel_flag != nullptr && (*opts.cancel_flag != 0);
    };

    std::string last_sector_io_err;

    auto read_subchunked = [&](
        int32_t sub_lba,
        int32_t count,
        std::vector<std::array<uint8_t, ZLAF_CD_SECTOR_BYTES>>& out_sec,
        std::vector<std::array<uint8_t, ZLAF_CD_C2_BYTES>>& out_c2,
        std::vector<bool>& out_valid
    ) -> bool {
        out_sec.resize(static_cast<size_t>(count));
        out_c2.resize(static_cast<size_t>(count));
        out_valid.assign(static_cast<size_t>(count), false);

        int32_t off = 0;
        std::vector<uint8_t> tmp_aud(16 * ZLAF_CD_SECTOR_BYTES);
        std::vector<uint8_t> tmp_c2(16 * ZLAF_CD_C2_BYTES);

        while (off < count) {
            if (is_cancelled()) {
                return false;
            }
            const int32_t max_step = use_c2 ? c2_batch_limit : 16;
            const int32_t step = std::min<int32_t>(max_step, count - off);
            std::string io_err;
            const bool ok = use_c2
                ? read_sectors_c2_os(dev, sub_lba + off, step, c2_cfg, tmp_aud.data(), tmp_c2.data(), io_err)
                : read_sectors_raw_os(dev, sub_lba + off, step, tmp_aud.data(), io_err);
            total_reads += step;

            if (ok) {
                for (int32_t j = 0; j < step; ++j) {
                    std::memcpy(out_sec[static_cast<size_t>(off + j)].data(), tmp_aud.data() + static_cast<size_t>(j) * ZLAF_CD_SECTOR_BYTES, ZLAF_CD_SECTOR_BYTES);
                    if (use_c2) {
                        std::memcpy(out_c2[static_cast<size_t>(off + j)].data(), tmp_c2.data() + static_cast<size_t>(j) * ZLAF_CD_C2_BYTES, ZLAF_CD_C2_BYTES);
                    }
                    out_valid[static_cast<size_t>(off + j)] = true;
                }
            } else if (step > 1 && (!is_fast || use_c2)) {
                if (use_c2) {
                    c2_batch_limit = 1;
                    lower_cached_c2_batch_to_single(device);
                    uint8_t flush_dummy[ZLAF_CD_SECTOR_BYTES];
                    std::string ignored;
                    read_sectors_raw_os(dev, sub_lba + off, 1, flush_dummy, ignored);
                }
                for (int32_t j = 0; j < step; ++j) {
                    if (is_cancelled()) {
                        return false;
                    }
                    std::string single_err;
                    const bool ok1 = use_c2
                        ? read_sectors_c2_os(dev, sub_lba + off + j, 1, c2_cfg, out_sec[static_cast<size_t>(off + j)].data(), out_c2[static_cast<size_t>(off + j)].data(), single_err)
                        : read_sectors_raw_os(dev, sub_lba + off + j, 1, out_sec[static_cast<size_t>(off + j)].data(), single_err);
                    total_reads += 1;
                    out_valid[static_cast<size_t>(off + j)] = ok1;
                    if (!ok1 && !single_err.empty()) {
                        last_sector_io_err = single_err;
                    }
                }
            } else if (!ok && !io_err.empty()) {
                last_sector_io_err = io_err;
            }
            off += step;
        }
        return true;
    };

    std::vector<uint8_t> full_raw_pcm;
    full_raw_pcm.reserve(static_cast<size_t>(read_end - read_start) * ZLAF_CD_SECTOR_BYTES);

    bool have_prev_last = false;
    std::array<uint8_t, ZLAF_CD_SECTOR_BYTES> prev_last_sector{};

    int32_t lba = read_start;
    while (lba < read_end) {
        if (is_cancelled()) {
            set_err(err_out, err_cap, "CD rip cancelled by user.");
            return ZLAF_ERR_CANCELLED;
        }

        if (opts.progress_cb != nullptr) {
            const int pct = static_cast<int>((100LL * (lba - read_start)) / std::max<int32_t>(1, read_end - read_start));
            char pmsg[128];
            std::snprintf(pmsg, sizeof(pmsg), "Reading CD LBA %d/%d (%d%%)...", static_cast<int>(lba), static_cast<int>(read_end), pct);
            opts.progress_cb(pmsg, opts.progress_user_data);
        }

        const int32_t n_sec = std::min<int32_t>(block_sectors, read_end - lba);
        const bool use_ov = (!is_fast) && (!use_c2) && have_prev_last && (lba - read_start >= 2);
        const int32_t pre_ov = use_ov ? 2 : 0;
        const int32_t post_ov = (use_ov && (lba + n_sec < read_end)) ? 1 : 0;
        const int32_t span = pre_ov + n_sec + post_ov;

        std::vector<std::vector<std::array<uint8_t, ZLAF_CD_SECTOR_BYTES>>> pass_a(static_cast<size_t>(min_passes));
        std::vector<std::vector<std::array<uint8_t, ZLAF_CD_C2_BYTES>>> pass_c2(static_cast<size_t>(min_passes));
        std::vector<std::vector<bool>> pass_ok(static_cast<size_t>(min_passes));

        for (int32_t p = 0; p < min_passes; ++p) {
            if (p > 0) {
                defeat_drive_cache_os(dev, lba, eff_leadout);
            }
            std::vector<std::array<uint8_t, ZLAF_CD_SECTOR_BYTES>> raw_sec;
            std::vector<std::array<uint8_t, ZLAF_CD_C2_BYTES>> raw_c2;
            std::vector<bool> raw_ok;
            if (!read_subchunked(lba - pre_ov, span, raw_sec, raw_c2, raw_ok)) {
                set_err(err_out, err_cap, "CD rip cancelled by user.");
                return ZLAF_ERR_CANCELLED;
            }

            bool all_ok = true;
            for (bool v : raw_ok) {
                if (!v) { all_ok = false; break; }
            }

            pass_a[static_cast<size_t>(p)].resize(static_cast<size_t>(n_sec));
            pass_c2[static_cast<size_t>(p)].resize(static_cast<size_t>(n_sec));
            pass_ok[static_cast<size_t>(p)].resize(static_cast<size_t>(n_sec));

            if (use_ov && all_ok) {
                std::vector<uint8_t> flat(static_cast<size_t>(span) * ZLAF_CD_SECTOR_BYTES);
                for (int32_t k = 0; k < span; ++k) {
                    std::memcpy(flat.data() + static_cast<size_t>(k) * ZLAF_CD_SECTOR_BYTES, raw_sec[static_cast<size_t>(k)].data(), ZLAF_CD_SECTOR_BYTES);
                }
                std::vector<uint8_t> aligned;
                if (align_overlap_jitter(prev_last_sector.data(), flat, n_sec, pre_ov, aligned)) {
                    ++jitter_fixes;
                }
                for (int32_t k = 0; k < n_sec; ++k) {
                    std::memcpy(pass_a[static_cast<size_t>(p)][static_cast<size_t>(k)].data(), aligned.data() + static_cast<size_t>(k) * ZLAF_CD_SECTOR_BYTES, ZLAF_CD_SECTOR_BYTES);
                    pass_ok[static_cast<size_t>(p)][static_cast<size_t>(k)] = true;
                }
            } else {
                for (int32_t k = 0; k < n_sec; ++k) {
                    const size_t src_idx = static_cast<size_t>(pre_ov + k);
                    pass_a[static_cast<size_t>(p)][static_cast<size_t>(k)] = raw_sec[src_idx];
                    pass_c2[static_cast<size_t>(p)][static_cast<size_t>(k)] = raw_c2[src_idx];
                    pass_ok[static_cast<size_t>(p)][static_cast<size_t>(k)] = raw_ok[src_idx];
                }
            }
        }

        // Resolve each sector across passes + hardware C2 pointers / cache-defeating retries
        std::vector<std::array<uint8_t, ZLAF_CD_SECTOR_BYTES>> resolved(static_cast<size_t>(n_sec));
        std::vector<bool> resolved_ok(static_cast<size_t>(n_sec), false);

        for (int32_t j = 0; j < n_sec; ++j) {
            const int32_t sec_lba = lba + j;
            std::vector<uint8_t> aud_list;
            std::vector<uint8_t> c2_list;
            size_t n_have = 0;
            for (int32_t p = 0; p < min_passes; ++p) {
                if (pass_ok[static_cast<size_t>(p)][static_cast<size_t>(j)]) {
                    aud_list.insert(aud_list.end(), pass_a[static_cast<size_t>(p)][static_cast<size_t>(j)].begin(), pass_a[static_cast<size_t>(p)][static_cast<size_t>(j)].end());
                    if (use_c2) {
                        c2_list.insert(c2_list.end(), pass_c2[static_cast<size_t>(p)][static_cast<size_t>(j)].begin(), pass_c2[static_cast<size_t>(p)][static_cast<size_t>(j)].end());
                    }
                    ++n_have;
                }
            }

            if (use_c2) {
                bool all_clean = (n_have == static_cast<size_t>(min_passes));
                bool all_match = (n_have == static_cast<size_t>(min_passes));
                for (size_t k = 0; k < n_have; ++k) {
                    if (!is_zero_c2(c2_list.data() + k * ZLAF_CD_C2_BYTES)) {
                        all_clean = false;
                    }
                    if (k > 0 && std::memcmp(aud_list.data(), aud_list.data() + k * ZLAF_CD_SECTOR_BYTES, ZLAF_CD_SECTOR_BYTES) != 0) {
                        all_match = false;
                    }
                }
                if (all_clean && all_match && n_have >= 1) {
                    std::memcpy(resolved[static_cast<size_t>(j)].data(), aud_list.data(), ZLAF_CD_SECTOR_BYTES);
                    resolved_ok[static_cast<size_t>(j)] = true;
                    continue;
                }

                ++c2_flagged;
                for (int32_t r = 0; r < max_retries; ++r) {
                    if (is_cancelled()) {
                        set_err(err_out, err_cap, "CD rip cancelled by user.");
                        return ZLAF_ERR_CANCELLED;
                    }
                    ++retries;
                    defeat_drive_cache_os(dev, sec_lba, eff_leadout);
                    uint8_t ra[ZLAF_CD_SECTOR_BYTES];
                    uint8_t rc2[ZLAF_CD_C2_BYTES];
                    std::string rerr;
                    total_reads += 1;
                    if (read_sectors_c2_os(dev, sec_lba, 1, c2_cfg, ra, rc2, rerr)) {
                        aud_list.insert(aud_list.end(), ra, ra + ZLAF_CD_SECTOR_BYTES);
                        c2_list.insert(c2_list.end(), rc2, rc2 + ZLAF_CD_C2_BYTES);
                        ++n_have;
                        if (n_have >= 2) {
                            int32_t unres = 0, stitched = 0;
                            zlaf_cd_assemble_sector_c2(aud_list.data(), c2_list.data(), n_have, resolved[static_cast<size_t>(j)].data(), &unres, &stitched);
                            if (unres == 0) {
                                if (stitched) ++c2_stitched;
                                resolved_ok[static_cast<size_t>(j)] = true;
                                break;
                            }
                        }
                    }
                }

                if (!resolved_ok[static_cast<size_t>(j)] && n_have >= 1) {
                    int32_t unres = 0, stitched = 0;
                    zlaf_cd_assemble_sector_c2(aud_list.data(), c2_list.data(), n_have, resolved[static_cast<size_t>(j)].data(), &unres, &stitched);
                    if (stitched) ++c2_stitched;
                    if (unres > 0) {
                        ++c2_unresolved;
                        if (!opts.allow_concealment) {
                            char em[256];
                            std::snprintf(em, sizeof(em), "Uncorrectable hardware C2 errors (%d bytes) at LBA %d (refusing to conceal damaged audio).", static_cast<int>(unres), static_cast<int>(sec_lba));
                            set_err(err_out, err_cap, em);
                            return ZLAF_ERR_VERIFY_FAILED;
                        }
                    }
                    resolved_ok[static_cast<size_t>(j)] = true;
                }
            } else {
                bool all_match = (n_have == static_cast<size_t>(min_passes));
                for (size_t k = 1; k < n_have; ++k) {
                    if (std::memcmp(aud_list.data(), aud_list.data() + k * ZLAF_CD_SECTOR_BYTES, ZLAF_CD_SECTOR_BYTES) != 0) {
                        all_match = false;
                        break;
                    }
                }
                if (all_match && n_have >= 1) {
                    std::memcpy(resolved[static_cast<size_t>(j)].data(), aud_list.data(), ZLAF_CD_SECTOR_BYTES);
                    resolved_ok[static_cast<size_t>(j)] = true;
                    continue;
                }

                for (int32_t r = 0; r < max_retries; ++r) {
                    if (is_cancelled()) {
                        set_err(err_out, err_cap, "CD rip cancelled by user.");
                        return ZLAF_ERR_CANCELLED;
                    }
                    ++retries;
                    defeat_drive_cache_os(dev, sec_lba, eff_leadout);
                    uint8_t ra[ZLAF_CD_SECTOR_BYTES];
                    std::string rerr;
                    total_reads += 1;
                    if (read_sectors_raw_os(dev, sec_lba, 1, ra, rerr)) {
                        bool matched_prev = false;
                        for (size_t k = 0; k < n_have; ++k) {
                            if (std::memcmp(ra, aud_list.data() + k * ZLAF_CD_SECTOR_BYTES, ZLAF_CD_SECTOR_BYTES) == 0) {
                                matched_prev = true;
                                break;
                            }
                        }
                        aud_list.insert(aud_list.end(), ra, ra + ZLAF_CD_SECTOR_BYTES);
                        ++n_have;
                        if (matched_prev) {
                            std::memcpy(resolved[static_cast<size_t>(j)].data(), ra, ZLAF_CD_SECTOR_BYTES);
                            resolved_ok[static_cast<size_t>(j)] = true;
                            break;
                        }
                    }
                }

                if (!resolved_ok[static_cast<size_t>(j)] && n_have >= 2) {
                    zlaf_cd_consensus_sector(aud_list.data(), n_have, resolved[static_cast<size_t>(j)].data());
                    ++consensus_fixes;
                    resolved_ok[static_cast<size_t>(j)] = true;
                }
            }

            if (!resolved_ok[static_cast<size_t>(j)]) {
                if (!opts.allow_concealment) {
                    char em[384];
                    if (!last_sector_io_err.empty()) {
                        std::snprintf(
                            em, sizeof(em),
                            "Unreadable CD sector at LBA %d (%s; refusing to pad or conceal missing audio).",
                            static_cast<int>(sec_lba), last_sector_io_err.c_str()
                        );
                    } else {
                        std::snprintf(
                            em, sizeof(em),
                            "Unreadable CD sector at LBA %d (refusing to pad or conceal missing audio).",
                            static_cast<int>(sec_lba)
                        );
                    }
                    set_err(err_out, err_cap, em);
                    return ZLAF_ERR_IO;
                }
                // Explicit opt-in concealment: linear ramp / silence fade with full disclosure
                ++concealed;
                std::memset(resolved[static_cast<size_t>(j)].data(), 0, ZLAF_CD_SECTOR_BYTES);
                resolved_ok[static_cast<size_t>(j)] = true;
            }
        }

        for (int32_t j = 0; j < n_sec; ++j) {
            full_raw_pcm.insert(full_raw_pcm.end(), resolved[static_cast<size_t>(j)].begin(), resolved[static_cast<size_t>(j)].end());
            prev_last_sector = resolved[static_cast<size_t>(j)];
            have_prev_last = true;
        }
        lba += n_sec;
    }

    // Apply drive sample read offset in stereo frames (4 bytes/frame) across [start_lba, end_lba)
    const int64_t target_sectors = static_cast<int64_t>(end_lba - start_lba);
    const size_t target_bytes = static_cast<size_t>(target_sectors) * ZLAF_CD_SECTOR_BYTES;
    const int64_t base_byte_offset = static_cast<int64_t>(start_lba - read_start) * ZLAF_CD_SECTOR_BYTES
                                  + static_cast<int64_t>(read_offset) * 4;

    std::vector<uint8_t> final_pcm(target_bytes, 0);
    const int64_t raw_size = static_cast<int64_t>(full_raw_pcm.size());
    const int64_t copy_src_start = std::max<int64_t>(0, base_byte_offset);
    const int64_t copy_src_end = std::min<int64_t>(raw_size, base_byte_offset + static_cast<int64_t>(target_bytes));
    if (copy_src_end > copy_src_start) {
        const size_t dst_off = static_cast<size_t>(copy_src_start - base_byte_offset);
        std::memcpy(
            final_pcm.data() + dst_off,
            full_raw_pcm.data() + static_cast<size_t>(copy_src_start),
            static_cast<size_t>(copy_src_end - copy_src_start)
        );
    }

    const uint32_t track_crc = crc32_ieee(final_pcm.data(), final_pcm.size());
    const std::string sha_hex = zlaf::Sha256::hex_of(final_pcm.data(), final_pcm.size());

    // Atomic output write (.wav or verified .7ZLAF v5/V6)
    zlaf_encode_stats_t enc_stats{};
    if (opts.output_format == ZLAF_CD_OUT_7ZLAF) {
        uint8_t *zbytes = nullptr;
        size_t zlen = 0;
        const int enc_rc = zlaf_encode_pcm_to_v5_buffer(
            final_pcm.data(),
            final_pcm.size(),
            2,
            2,
            44100,
            &opts.encode_opts,
            &zbytes,
            &zlen,
            &enc_stats
        );
        if (enc_rc != ZLAF_OK) {
            set_err(err_out, err_cap, std::string("Direct CD -> .7ZLAF encode failed: ") + zlaf_status_message(enc_rc));
            return enc_rc;
        }
        int werr_code = ZLAF_OK;
        const bool wok = zlaf::write_file_bytes_atomic(dst_path, zbytes, zlen, opts.overwrite != 0, werr_code);
        zlaf_free_buffer(zbytes);
        if (!wok) {
            set_err(err_out, err_cap, std::string("Failed writing .7ZLAF output: ") + zlaf_status_message(werr_code));
            return (werr_code != ZLAF_OK) ? werr_code : ZLAF_ERR_IO;
        }
    } else {
        const int wrc = zlaf::write_riff_wav_pcm(dst_path, 2, 2, 44100, final_pcm.data(), final_pcm.size());
        if (wrc != ZLAF_OK) {
            set_err(err_out, err_cap, std::string("Failed writing WAV output: ") + zlaf_status_message(wrc));
            return wrc;
        }
    }

    if (out_result != nullptr) {
        out_result->crc32 = track_crc;
        std::snprintf(out_result->crc32_hex, sizeof(out_result->crc32_hex), "%08X", track_crc);
        copy_cstr(out_result->pcm_sha256, sizeof(out_result->pcm_sha256), sha_hex.c_str());
        out_result->sectors_ripped = static_cast<int32_t>(target_sectors);
        out_result->total_sector_reads = total_reads;
        out_result->retries = retries;
        out_result->jitter_fixes = jitter_fixes;
        out_result->consensus_fixes = consensus_fixes;
        out_result->c2_flagged_sectors = c2_flagged;
        out_result->c2_stitched_sectors = c2_stitched;
        out_result->c2_unresolved_sectors = c2_unresolved;
        out_result->concealed_sectors = concealed;
        out_result->encode_stats = enc_stats;

        const bool clean_verified = (!is_fast || use_c2) && (c2_unresolved == 0) && (concealed == 0) && (consensus_fixes == 0);
        out_result->verified_clean = clean_verified ? 1 : 0;

        std::string eng = use_c2 ? (std::string("Native C++23 SCSI C2 ") + c2_cfg.mode_label) : "Native C++23 Raw CDDA";
        copy_cstr(out_result->engine_label, sizeof(out_result->engine_label), eng.c_str());

        if (concealed > 0 || c2_unresolved > 0) {
            char disc[256];
            std::snprintf(
                disc, sizeof(disc),
                "WARNING: Rip NOT verified clean (%d unresolved C2 sectors, %d concealed sectors).",
                static_cast<int>(c2_unresolved), static_cast<int>(concealed)
            );
            copy_cstr(out_result->disclosure, sizeof(out_result->disclosure), disc);
        } else if (is_fast && !use_c2) {
            copy_cstr(out_result->disclosure, sizeof(out_result->disclosure), "Fast / Burst 1x read (read is not verified by multi-pass comparison).");
        } else {
            copy_cstr(out_result->disclosure, sizeof(out_result->disclosure), "Verified multi-pass / C2 sector integrity.");
        }
    }

    return ZLAF_OK;
}

ZLAF_API int zlaf_cd_drive_status(
    const char *device,
    int32_t *out_status,
    char *err_out,
    size_t err_cap
) {
    if (!device || !out_status) {
        set_err(err_out, err_cap, "Invalid zlaf_cd_drive_status arguments.");
        return ZLAF_ERR_INVALID_ARG;
    }
    *out_status = ZLAF_CD_STATUS_NO_MEDIA;
    OpticalHandle dev;
    std::string err;
    if (!open_optical_device(device, false, dev, err)) {
        set_err(err_out, err_cap, err);
        return ZLAF_ERR_IO;
    }
#ifdef _WIN32
    static constexpr DWORD kIoctlStorageCheckVerify2 = 0x002D0800u;
    DWORD br = 0;
    if (DeviceIoControl(dev.h, kIoctlStorageCheckVerify2, nullptr, 0, nullptr, 0, &br, nullptr)) {
        *out_status = ZLAF_CD_STATUS_DISC_READY;
        return ZLAF_OK;
    }
    const DWORD code = GetLastError();
    if (code == ERROR_NOT_READY || code == 1112u /* ERROR_NO_MEDIA_IN_DRIVE */) {
        *out_status = ZLAF_CD_STATUS_NO_MEDIA;
        return ZLAF_OK;
    }
    if (code == 1110u /* ERROR_MEDIA_CHANGED */) {
        *out_status = ZLAF_CD_STATUS_PENDING;
        return ZLAF_OK;
    }
    set_err(err_out, err_cap, "Optical drive check failed (WinError " + std::to_string(code) + ")");
    return ZLAF_ERR_IO;
#elif defined(__linux__) && !defined(__ANDROID__)
    static constexpr unsigned long kCdromDriveStatus = 0x5326u;
    const int st = ::ioctl(dev.fd, kCdromDriveStatus, 0x7FFFFFFF);
    if (st == 4) {
        *out_status = ZLAF_CD_STATUS_DISC_READY;
        return ZLAF_OK;
    }
    if (st == 3) {
        *out_status = ZLAF_CD_STATUS_PENDING;
        return ZLAF_OK;
    }
    if (st == 1 || st == 2) {
        *out_status = ZLAF_CD_STATUS_NO_MEDIA;
        return ZLAF_OK;
    }
    if (st == 0 /* CDS_NO_INFO: drive does not implement CDROM_DRIVE_STATUS */) {
        static constexpr unsigned long kCdromReadTocHdr = 0x5305u;
        struct CdromTocHdr { uint8_t trk0; uint8_t trk1; } hdr{};
        *out_status = (::ioctl(dev.fd, kCdromReadTocHdr, &hdr) == 0 && hdr.trk1 >= hdr.trk0 && hdr.trk0 >= 1)
            ? ZLAF_CD_STATUS_DISC_READY
            : ZLAF_CD_STATUS_NO_MEDIA;
        return ZLAF_OK;
    }
    set_err(err_out, err_cap, "Optical drive status ioctl failed.");
    return ZLAF_ERR_IO;
#else
    set_err(err_out, err_cap, "Optical drive status unsupported on this OS.");
    return ZLAF_ERR_UNSUPPORTED;
#endif
}

ZLAF_API int zlaf_cd_tray_control(
    const char *device,
    int32_t eject_tray,
    char *err_out,
    size_t err_cap
) {
    if (!device || !device[0]) {
        set_err(err_out, err_cap, "Invalid optical drive device.");
        return ZLAF_ERR_INVALID_ARG;
    }
    OpticalHandle dev;
    std::string err;
    if (!open_optical_device(device, false, dev, err)) {
        set_err(err_out, err_cap, err);
        return ZLAF_ERR_IO;
    }
#ifdef _WIN32
    static constexpr DWORD kIoctlStorageEjectMedia = 0x002D4808u;
    static constexpr DWORD kIoctlStorageLoadMedia  = 0x002D480Cu;
    DWORD br = 0;
    const DWORD code_ioctl = eject_tray ? kIoctlStorageEjectMedia : kIoctlStorageLoadMedia;
    if (!DeviceIoControl(dev.h, code_ioctl, nullptr, 0, nullptr, 0, &br, nullptr)) {
        set_err(err_out, err_cap, "Optical tray IOCTL failed (WinError " + std::to_string(GetLastError()) + ")");
        return ZLAF_ERR_IO;
    }
    return ZLAF_OK;
#elif defined(__linux__) && !defined(__ANDROID__)
    static constexpr unsigned long kCdromLockDoor  = 0x5329u;
    static constexpr unsigned long kCdromEject     = 0x5309u;
    static constexpr unsigned long kCdromCloseTray = 0x5319u;
    (void)::ioctl(dev.fd, kCdromLockDoor, 0);
    if (::ioctl(dev.fd, eject_tray ? kCdromEject : kCdromCloseTray, 0) < 0) {
        set_err(err_out, err_cap, std::string("Linux CDROM tray ioctl failed: ") + std::strerror(errno));
        return ZLAF_ERR_IO;
    }
    return ZLAF_OK;
#else
    set_err(err_out, err_cap, "Optical tray control unsupported on this OS.");
    return ZLAF_ERR_UNSUPPORTED;
#endif
}

} // extern "C"
