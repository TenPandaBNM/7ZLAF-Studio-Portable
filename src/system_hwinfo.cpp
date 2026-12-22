#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef ZLAF_HAS_HWINFO
  #include <hwinfo/cpu.h>
  #include <hwinfo/ram.h>
#endif

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  #include <intrin.h>
  #define ZLAF_X86_CPUID 1
#elif defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
  #include <cpuid.h>
  #define ZLAF_X86_CPUID 1
#endif

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <dxgi.h>
#elif defined(__linux__)
  #include <sys/sysinfo.h>
  #include <unistd.h>
#elif defined(__unix__) || defined(__APPLE__)
  #include <unistd.h>
#endif

namespace {

std::string sanitize_single_line(std::string_view sv) {
    std::string out(sv);
    for (char& ch : out) {
        if (static_cast<unsigned char>(ch) < 32 || ch == 127) {
            ch = ' ';
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

#ifdef _WIN32
std::string wide_to_utf8_hw(const wchar_t *w) {
    if (!w || !w[0]) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

void append_dxgi_gpus(std::ostringstream& oss) {
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || !factory) {
        oss << "GPU: DXGI adapter enumeration unavailable.\n";
        return;
    }

    UINT idx = 0;
    int gpu_count = 0;
    IDXGIAdapter1 *adapter = nullptr;
    while (factory->EnumAdapters1(idx++, &adapter) != DXGI_ERROR_NOT_FOUND) {
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc))) {
            // Skip Microsoft Basic Render Driver software fallback when hardware GPUs are present
            const bool is_software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 ||
                                     (desc.VendorId == 0x1414 && desc.DeviceId == 0x008C);
            if (!is_software) {
                const std::string name = sanitize_single_line(wide_to_utf8_hw(desc.Description));
                const double vram_gib = static_cast<double>(desc.DedicatedVideoMemory) / (1024.0 * 1024.0 * 1024.0);
                const char *gtype = (vram_gib >= 1.5) ? "discrete" : "integrated";
                char line[512];
                std::snprintf(
                    line, sizeof(line),
                    "GPU: %s [%04x:%04x] | type: %s | dedicated VRAM: %.2f GiB\n",
                    name.c_str(),
                    static_cast<unsigned>(desc.VendorId & 0xFFFFu),
                    static_cast<unsigned>(desc.DeviceId & 0xFFFFu),
                    gtype,
                    vram_gib
                );
                oss << line;
                ++gpu_count;
            }
        }
        adapter->Release();
    }
    factory->Release();

    if (gpu_count == 0) {
        oss << "GPU: No hardware display adapter exposed by DXGI (sandbox/VM restrictions may apply).\n";
    }
}
#elif defined(__linux__) && !defined(__ANDROID__)
void append_linux_pci_gpus(std::ostringstream& oss) {
    int count = 0;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/sys/bus/pci/devices", ec)) {
        std::ifstream cf(entry.path() / "class");
        std::string cls;
        if (!(cf >> cls)) continue;
        unsigned long cv = std::strtoul(cls.c_str(), nullptr, 16);
        if ((cv >> 16) != 0x03UL) continue;
        std::string ven, dev;
        std::ifstream(entry.path() / "vendor") >> ven;
        std::ifstream(entry.path() / "device") >> dev;
        oss << "GPU: PCI " << entry.path().filename().string()
            << " | vendor " << ven << " | device " << dev << "\n";
        ++count;
    }
    if (count == 0) {
        oss << "GPU: No display-class PCI adapter exposed by /sys/bus/pci/devices.\n";
    }
}
#endif

std::string detect_isa_capability_summary() {
#ifdef ZLAF_X86_CPUID
    bool sse2 = false, avx = false, avx2 = false, avx512f = false;
  #ifdef _MSC_VER
    int info[4]{};
    __cpuid(info, 0);
    const int max_id = info[0];
    if (max_id >= 1) {
        __cpuid(info, 1);
        sse2 = (info[3] & (1 << 26)) != 0;
        const bool osxsave = (info[2] & (1 << 27)) != 0;
        const bool avx_bit = (info[2] & (1 << 28)) != 0;
        if (osxsave && avx_bit) {
            const unsigned long long xcr0 = _xgetbv(0);
            avx = ((xcr0 & 0x6ULL) == 0x6ULL);
            if (max_id >= 7) {
                int info7[4]{};
                __cpuidex(info7, 7, 0);
                if (avx) {
                    avx2 = (info7[1] & (1 << 5)) != 0;
                }
                if ((xcr0 & 0xE6ULL) == 0xE6ULL) {
                    avx512f = (info7[1] & (1 << 16)) != 0;
                }
            }
        }
    }
  #else
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    if (__get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
        sse2 = (edx & (1u << 26)) != 0;
        const bool osxsave = (ecx & (1u << 27)) != 0;
        const bool avx_bit = (ecx & (1u << 28)) != 0;
        if (osxsave && avx_bit) {
            uint32_t xcr0_lo = 0, xcr0_hi = 0;
            __asm__ __volatile__(".byte 0x0f, 0x01, 0xd0" : "=a"(xcr0_lo), "=d"(xcr0_hi) : "c"(0));
            const uint64_t xcr0 = (static_cast<uint64_t>(xcr0_hi) << 32) | xcr0_lo;
            avx = ((xcr0 & 0x6ULL) == 0x6ULL);
            if (__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) {
                if (avx) {
                    avx2 = (ebx & (1u << 5)) != 0;
                }
                if ((xcr0 & 0xE6ULL) == 0xE6ULL) {
                    avx512f = (ebx & (1u << 16)) != 0;
                }
            }
        }
    }
  #endif
    char buf[256];
    std::snprintf(
        buf, sizeof(buf),
        "CPU ISA features: SSE2=%s, AVX=%s, AVX2=%s, AVX512F=%s\n"
        "Native C++23 codec path: baseline portable build (no AVX-512 or GPU shared memory required).",
        sse2 ? "yes" : "no",
        avx ? "yes" : "no",
        avx2 ? "yes" : "no",
        avx512f ? "yes" : "no"
    );
    return buf;
#elif defined(__aarch64__) || defined(_M_ARM64)
    return "CPU ISA features: ARM64 / ASIMD NEON=yes\n"
           "Native C++23 codec path: baseline portable build (no GPU shared memory required).";
#else
    return "CPU ISA features: baseline portable C++23 target.";
#endif
}

std::string detect_os_summary() {
#ifdef _WIN32
    return "Windows (x86_64 native Win32 / WASAPI)";
#elif defined(__ANDROID__)
    return "Android (NDK native)";
#elif defined(__linux__)
    std::ifstream f("/etc/os-release");
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("PRETTY_NAME=", 0) == 0) {
            std::string v = line.substr(12);
            if (v.size() >= 2 && v.front() == '"' && v.back() == '"') {
                v = v.substr(1, v.size() - 2);
            }
            return "Linux (" + v + ")";
        }
    }
    return "Linux (native)";
#else
    return "POSIX";
#endif
}

void append_native_os_ram(std::ostringstream& oss) {
#ifdef _WIN32
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys > 0) {
        char rbuf[96];
        std::snprintf(rbuf, sizeof(rbuf), "%.2f GiB total (%.2f GiB available)",
                      static_cast<double>(ms.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0),
                      static_cast<double>(ms.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0));
        oss << "RAM: " << rbuf << "\n";
        return;
    }
#elif defined(__linux__)
    uint64_t total_bytes = 0;
    uint64_t avail_bytes = 0;
    uint64_t mem_free_kb = 0;
    std::ifstream meminfo("/proc/meminfo");
    std::string line;
    while (std::getline(meminfo, line)) {
        unsigned long long kb = 0;
        if (std::sscanf(line.c_str(), "MemTotal: %llu kB", &kb) == 1) {
            total_bytes = static_cast<uint64_t>(kb) * 1024ULL;
        } else if (std::sscanf(line.c_str(), "MemAvailable: %llu kB", &kb) == 1) {
            avail_bytes = static_cast<uint64_t>(kb) * 1024ULL;
        } else if (std::sscanf(line.c_str(), "MemFree: %llu kB", &kb) == 1 ||
                   std::sscanf(line.c_str(), "Buffers: %llu kB", &kb) == 1 ||
                   std::sscanf(line.c_str(), "Cached: %llu kB", &kb) == 1) {
            mem_free_kb += static_cast<uint64_t>(kb);
        }
    }
    if (avail_bytes == 0 && mem_free_kb > 0) {
        avail_bytes = mem_free_kb * 1024ULL;
    }
    if (total_bytes == 0) {
        struct sysinfo si{};
        if (sysinfo(&si) == 0 && si.totalram > 0) {
            const uint64_t unit = (si.mem_unit > 0) ? static_cast<uint64_t>(si.mem_unit) : 1ULL;
            total_bytes = static_cast<uint64_t>(si.totalram) * unit;
            if (avail_bytes == 0) {
                avail_bytes = (static_cast<uint64_t>(si.freeram) + static_cast<uint64_t>(si.bufferram)) * unit;
            }
        }
    }
    if (total_bytes > 0) {
        char rbuf[96];
        constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
        if (avail_bytes > 0) {
            std::snprintf(rbuf, sizeof(rbuf), "%.2f GiB total (%.2f GiB available)",
                          static_cast<double>(total_bytes) / kGiB,
                          static_cast<double>(avail_bytes) / kGiB);
        } else {
            std::snprintf(rbuf, sizeof(rbuf), "%.2f GiB total",
                          static_cast<double>(total_bytes) / kGiB);
        }
        oss << "RAM: " << rbuf << "\n";
        return;
    }
#elif (defined(__unix__) || defined(__APPLE__)) && defined(_SC_PHYS_PAGES) && defined(_SC_PAGESIZE)
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long page_size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && page_size > 0) {
        const double total_gib = (static_cast<double>(pages) * static_cast<double>(page_size)) /
                                 (1024.0 * 1024.0 * 1024.0);
        char rbuf[64];
        std::snprintf(rbuf, sizeof(rbuf), "%.2f GiB total", total_gib);
        oss << "RAM: " << rbuf << "\n";
        return;
    }
#endif
    oss << "RAM: Native OS memory query unavailable\n";
}

} // namespace

extern "C" {

ZLAF_API int32_t zlaf_detect_hwi_logical_cpus(void) {
#ifdef ZLAF_HAS_HWINFO
    static std::once_flag once;
    static int32_t cached_logical = 0;
    std::call_once(once, []() {
        if (auto cpus = hwinfo::cpus()) {
            int32_t sum = 0;
            for (const auto& c : *cpus) {
                sum += static_cast<int32_t>(c.logical_cores);
            }
            if (sum > 0) {
                cached_logical = sum;
            }
        }
    });
    return cached_logical;
#else
    return 0;
#endif
}

ZLAF_API int zlaf_collect_system_info(
    char *report_out,
    size_t report_cap
) {
    if (report_out == nullptr || report_cap == 0) {
        return ZLAF_ERR_INVALID_ARG;
    }

    std::ostringstream oss;
    oss << "7ZLAF Studio Native C++23 System & Hardware Report (" << zlaf_version_string() << ")\n";
    oss << "OS: " << detect_os_summary() << "\n";
    const unsigned std_cpus = std::thread::hardware_concurrency();
    oss << "OS Logical CPUs: " << (std_cpus > 0 ? std_cpus : 1u) << "\n";
    oss << detect_isa_capability_summary() << "\n";

#ifdef ZLAF_HAS_HWINFO
  #ifdef _WIN32
    oss << "Hardware source: In-process lfreist/hwinfo 2.0.0 (MIT) + Native OS DXGI GPU inventory\n\n";
  #elif defined(__linux__) && !defined(__ANDROID__)
    oss << "Hardware source: In-process lfreist/hwinfo 2.0.0 (MIT) + Native OS sysfs/DRM inventory\n\n";
  #else
    oss << "Hardware source: In-process lfreist/hwinfo 2.0.0 (MIT) + Native OS hardware inventory\n\n";
  #endif
    if (auto cpus = hwinfo::cpus()) {
        for (const auto& cpu : *cpus) {
            oss << "CPU: " << sanitize_single_line(cpu.model)
                << " | physical cores: " << cpu.physical_cores
                << " | logical threads: " << cpu.logical_cores
                << (cpu.is_hybrid() ? " | topology: hybrid" : "") << "\n";
        }
    } else {
        oss << "CPU: hwinfo query unavailable (" << cpus.error().message() << ")\n";
    }

    if (auto mem = hwinfo::memory()) {
        char rbuf[64];
        std::snprintf(rbuf, sizeof(rbuf), "%.2f GiB", mem->total.to(hwinfo::ByteUnit::GiB));
        oss << "RAM: " << rbuf << "\n";
    } else {
        append_native_os_ram(oss);
    }
#else
    oss << "Hardware source: Native OS hardware inventory\n\n";
    append_native_os_ram(oss);
#endif

#ifdef _WIN32
    append_dxgi_gpus(oss);
#elif defined(__linux__) && !defined(__ANDROID__)
    append_linux_pci_gpus(oss);
#endif

    const std::string text = oss.str();
    const size_t n = std::min(report_cap - 1, text.size());
    std::memcpy(report_out, text.data(), n);
    report_out[n] = '\0';
    return ZLAF_OK;
}

} // extern "C"
