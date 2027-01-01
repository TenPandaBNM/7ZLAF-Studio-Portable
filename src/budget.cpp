#include "zlaf/zlaf_core.h"

#include <pandaco/pandaco.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <sched.h>
#endif

namespace {

/* Native C++23 in-process thread pool memory budgets (no Python interpreter duplication!) */
constexpr uint64_t MIN_TOTAL_RAM_BYTES   = 1536ULL * 1024ULL * 1024ULL; /* 1.5 GiB floor for multi-thread */
constexpr uint64_t MAIN_RESERVE_BYTES    =  192ULL * 1024ULL * 1024ULL; /* 192 MiB main buffer reserve */
constexpr uint64_t PER_WORKER_BYTES      =   48ULL * 1024ULL * 1024ULL; /*  48 MiB per native C++ worker */

constexpr uint64_t DECODER_WORKING_OVERHEAD_BYTES = 64ULL * 1024ULL * 1024ULL; /* modest decode working set */

thread_local uint64_t g_test_avail_mem_override = 0;
thread_local uint64_t g_test_total_mem_override = 0;
thread_local bool g_test_mem_override_active = false;

void copy_cstr(char *dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    size_t n = std::min(cap - 1, src.size());
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

std::string trim_sv(std::string_view sv) {
    size_t b = 0;
    while (b < sv.size() && static_cast<unsigned char>(sv[b]) <= 0x20u) ++b;
    size_t e = sv.size();
    while (e > b && static_cast<unsigned char>(sv[e - 1]) <= 0x20u) --e;
    return std::string(sv.substr(b, e - b));
}

void detect_os_cpus(int32_t &logical_out, int32_t &affinity_out) {
    unsigned hw = std::thread::hardware_concurrency();
    int32_t logical = (hw > 0) ? static_cast<int32_t>(hw) : 1;
    int32_t avail = logical;

#ifdef _WIN32
    DWORD_PTR proc_mask = 0;
    DWORD_PTR sys_mask = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &proc_mask, &sys_mask) && proc_mask != 0) {
        int32_t bits = static_cast<int32_t>(std::popcount(static_cast<uint64_t>(proc_mask)));
        if (bits > 0) avail = std::min(avail, bits);
    }
#elif defined(__linux__)
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof(set), &set) == 0) {
        int cnt = CPU_COUNT(&set);
        if (cnt > 0) avail = std::min(avail, static_cast<int32_t>(cnt));
    }
#endif
    logical_out = std::max<int32_t>(1, logical);
    affinity_out = std::max<int32_t>(1, avail);
}

void detect_os_memory(uint64_t &avail_out, uint64_t &total_out) {
    avail_out = 0;
    total_out = 0;
    if (g_test_mem_override_active) {
        avail_out = g_test_avail_mem_override;
        total_out = g_test_total_mem_override;
        return;
    }
#ifdef _WIN32
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem) && mem.ullTotalPhys > 0) {
        avail_out = static_cast<uint64_t>(mem.ullAvailPhys);
        total_out = static_cast<uint64_t>(mem.ullTotalPhys);
    }
#elif defined(__linux__)
    std::ifstream meminfo("/proc/meminfo");
    std::string line;
    uint64_t mem_free_kb = 0;
    while (std::getline(meminfo, line)) {
        unsigned long long kb = 0;
        if (std::sscanf(line.c_str(), "MemTotal: %llu kB", &kb) == 1) {
            total_out = static_cast<uint64_t>(kb) * 1024ULL;
        } else if (std::sscanf(line.c_str(), "MemAvailable: %llu kB", &kb) == 1) {
            avail_out = static_cast<uint64_t>(kb) * 1024ULL;
        } else if (std::sscanf(line.c_str(), "MemFree: %llu kB", &kb) == 1 ||
                   std::sscanf(line.c_str(), "Buffers: %llu kB", &kb) == 1 ||
                   std::sscanf(line.c_str(), "Cached: %llu kB", &kb) == 1) {
            mem_free_kb += static_cast<uint64_t>(kb);
        }
    }
    if (avail_out == 0 && mem_free_kb > 0) {
        avail_out = mem_free_kb * 1024ULL;
    }
    std::ifstream cg_max_f("/sys/fs/cgroup/memory.max");
    std::string cg_max_s;
    if (cg_max_f >> cg_max_s) {
        char *endp = nullptr;
        unsigned long long cg_max = std::strtoull(cg_max_s.c_str(), &endp, 10);
        if (endp && *endp == '\0' && cg_max > 0) {
            total_out = (total_out == 0) ? cg_max : std::min<uint64_t>(total_out, cg_max);
            std::ifstream cg_cur_f("/sys/fs/cgroup/memory.current");
            unsigned long long cg_cur = 0;
            if (cg_cur_f >> cg_cur) {
                uint64_t cg_avail = (cg_max > cg_cur) ? (cg_max - cg_cur) : 0;
                avail_out = (avail_out == 0) ? cg_avail : std::min<uint64_t>(avail_out, cg_avail);
            }
        }
    }
#endif
}

} // namespace

extern "C" {

ZLAF_API const char *zlaf_version_string(void) {
    return "0.0.7.0-b3";
}

/* Exported API name kept (UI apps display via zlaf_lzma_version_string);
 * the implementation is now libbamboozmr's version string (Phase 2 swap).
 * Lane C updates the display label text only. */
ZLAF_API const char *zlaf_lzma_version_string(void) {
    const char *v = pandaco_version_string();
    return v ? v : "";
}

ZLAF_API const char *zlaf_status_message(int status) {
    switch (status) {
        case ZLAF_OK:                return "OK";
        case ZLAF_ERR_INVALID_ARG:   return "Invalid argument";
        case ZLAF_ERR_CORRUPT:       return "Corrupt or invalid container/bitstream";
        case ZLAF_ERR_IO:            return "File I/O failure";
        case ZLAF_ERR_UNSUPPORTED:   return "Unsupported format or feature";
        case ZLAF_ERR_VERIFY_FAILED: return "Lossless SHA-256 verification failed";
        case ZLAF_ERR_FILE_EXISTS:   return "Destination file already exists";
        case ZLAF_ERR_OOM:           return "Out of memory";
        case ZLAF_ERR_CANCELLED:     return "Operation cancelled";
        default:                     return "Unknown error";
    }
}

ZLAF_API void zlaf_free_buffer(void *ptr) {
    std::free(ptr);
}

ZLAF_API void zlaf_free_probe_info(zlaf_probe_info_t *info) {
    if (!info) return;
    std::free(info->tags_json);
    std::free(info->artwork_data);
    std::memset(info, 0, sizeof(*info));
}

ZLAF_API void zlaf_free_decoded_audio(zlaf_decoded_audio_t *decoded) {
    if (!decoded) return;
    zlaf_free_probe_info(&decoded->info);
    std::free(decoded->pcm_data);
    std::memset(decoded, 0, sizeof(*decoded));
}

ZLAF_API void zlaf_free_media_tags(zlaf_media_tags_t *tags) {
    if (!tags) return;
    std::free(tags->artwork_data);
    std::memset(tags, 0, sizeof(*tags));
}

ZLAF_API int zlaf_normalize_backend(
    const char *backend,
    char *canonical_id_out,
    size_t canonical_id_cap,
    char *label_out,
    size_t label_cap
) {
    std::string key = backend ? trim_sv(backend) : "";
    const char *id = nullptr;
    const char *lbl = nullptr;

    if (key.empty() || key == ZLAF_BACKEND_V6_STANDARD || key == "low_end_parallel" ||
        key == ZLAF_LABEL_V6_STANDARD || key == "Low-end v5 parallel (CPU/RAM-bounded multi-core)") {
        id = ZLAF_BACKEND_V6_STANDARD;
        lbl = ZLAF_LABEL_V6_STANDARD;
    } else if (key == ZLAF_BACKEND_V6_POTATO || key == "low_end" ||
               key == ZLAF_LABEL_V6_POTATO || key == "Low-end compatible v5 (single-worker, lower memory)") {
        id = ZLAF_BACKEND_V6_POTATO;
        lbl = ZLAF_LABEL_V6_POTATO;
    } else if (key == ZLAF_BACKEND_V6_HIGH || key == ZLAF_LABEL_V6_HIGH) {
        id = ZLAF_BACKEND_V6_HIGH;
        lbl = ZLAF_LABEL_V6_HIGH;
    } else if (key == ZLAF_BACKEND_V6_EXPERIMENTAL || key == ZLAF_LABEL_V6_EXPERIMENTAL) {
        id = ZLAF_BACKEND_V6_EXPERIMENTAL;
        lbl = ZLAF_LABEL_V6_EXPERIMENTAL;
    } else if (key == ZLAF_BACKEND_CLASSIC || key == ZLAF_LABEL_CLASSIC) {
        id = ZLAF_BACKEND_CLASSIC;
        lbl = ZLAF_LABEL_CLASSIC;
    } else if (key == ZLAF_BACKEND_V7_CHUNKED || key == ZLAF_LABEL_V7_CHUNKED) {
        id = ZLAF_BACKEND_V7_CHUNKED;
        lbl = ZLAF_LABEL_V7_CHUNKED;
    } else {
        return ZLAF_ERR_INVALID_ARG;
    }

    copy_cstr(canonical_id_out, canonical_id_cap, id);
    copy_cstr(label_out, label_cap, lbl);
    return ZLAF_OK;
}

ZLAF_API void zlaf_detect_os_memory(uint64_t *avail_bytes_out, uint64_t *total_bytes_out) {
    uint64_t avail = 0, total = 0;
    detect_os_memory(avail, total);
    if (avail_bytes_out) *avail_bytes_out = avail;
    if (total_bytes_out) *total_bytes_out = total;
}

ZLAF_API void zlaf_test_override_os_memory(uint64_t avail_bytes, uint64_t total_bytes) {
    if (avail_bytes == 0 && total_bytes == 0) {
        g_test_mem_override_active = false;
        g_test_avail_mem_override = 0;
        g_test_total_mem_override = 0;
        return;
    }
    g_test_avail_mem_override = avail_bytes;
    g_test_total_mem_override = total_bytes;
    g_test_mem_override_active = true;
}

ZLAF_API uint64_t zlaf_decoder_ram_cap_bytes(void) {
    uint64_t avail = 0, total = 0;
    detect_os_memory(avail, total);
    (void)avail;
    if (total == 0) {
        return 0;
    }
    return (total / ZLAF_DECODER_RAM_CAP_DENOMINATOR) * ZLAF_DECODER_RAM_CAP_NUMERATOR;
}

ZLAF_API uint64_t zlaf_decoder_estimated_pcm_bytes(
    uint16_t channels,
    uint16_t sample_width,
    uint64_t num_frames
) {
    if (channels == 0 || sample_width == 0 || num_frames == 0) {
        return 0;
    }
    const uint64_t frame_bytes = static_cast<uint64_t>(channels) * static_cast<uint64_t>(sample_width);
    if (num_frames > UINT64_MAX / frame_bytes) {
        return UINT64_MAX;
    }
    return frame_bytes * num_frames;
}

ZLAF_API int zlaf_decoder_check_ram_budget(uint64_t estimated_pcm_bytes) {
    const uint64_t cap = zlaf_decoder_ram_cap_bytes();
    if (cap == 0) {
        return ZLAF_OK;
    }
    uint64_t need = estimated_pcm_bytes;
    if (need > UINT64_MAX - DECODER_WORKING_OVERHEAD_BYTES) {
        return ZLAF_ERR_OOM;
    }
    need += DECODER_WORKING_OVERHEAD_BYTES;
    if (need > cap) {
        return ZLAF_ERR_OOM;
    }
    return ZLAF_OK;
}

ZLAF_API void zlaf_decoder_format_budget_exceeded(
    char *msg_out,
    size_t msg_cap,
    uint64_t estimated_pcm_bytes,
    uint64_t ram_cap_bytes
) {
    if (!msg_out || msg_cap == 0) {
        return;
    }
    const uint64_t need = (estimated_pcm_bytes > UINT64_MAX - DECODER_WORKING_OVERHEAD_BYTES)
        ? UINT64_MAX
        : (estimated_pcm_bytes + DECODER_WORKING_OVERHEAD_BYTES);
    const uint64_t cap = ram_cap_bytes > 0 ? ram_cap_bytes : zlaf_decoder_ram_cap_bytes();
    char buf[320];
    std::snprintf(
        buf,
        sizeof(buf),
        "Decoder RAM budget exceeded: need %llu bytes (PCM %llu + %llu overhead) > %llu byte cap (%u/%u of total RAM).",
        static_cast<unsigned long long>(need),
        static_cast<unsigned long long>(estimated_pcm_bytes),
        static_cast<unsigned long long>(DECODER_WORKING_OVERHEAD_BYTES),
        static_cast<unsigned long long>(cap),
        ZLAF_DECODER_RAM_CAP_NUMERATOR,
        ZLAF_DECODER_RAM_CAP_DENOMINATOR
    );
    copy_cstr(msg_out, msg_cap, buf);
}

ZLAF_API int zlaf_resolve_worker_budget(
    const char *backend,
    int32_t hwi_logical_cpus,
    int32_t affinity_cpus_override,
    uint64_t avail_mem_override,
    uint64_t total_mem_override,
    int32_t max_workers_override,
    zlaf_worker_budget_t *out_budget
) {
    if (!out_budget) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_budget, 0, sizeof(*out_budget));

    int rc = zlaf_normalize_backend(
        backend,
        out_budget->backend_id,
        sizeof(out_budget->backend_id),
        out_budget->mode_label,
        sizeof(out_budget->mode_label)
    );
    if (rc != ZLAF_OK) return rc;

    int32_t os_logical = 1, os_affinity = 1;
    detect_os_cpus(os_logical, os_affinity);

    int32_t auto_hwi = hwi_logical_cpus;
    if (auto_hwi <= 0 && affinity_cpus_override <= 0 && avail_mem_override == 0 && total_mem_override == 0) {
        auto_hwi = zlaf_detect_hwi_logical_cpus();
    }

    int32_t eff_logical = (auto_hwi > 0) ? auto_hwi : os_logical;
    copy_cstr(
        out_budget->logical_source,
        sizeof(out_budget->logical_source),
        (auto_hwi > 0) ? "hwi" : "os_fallback"
    );

    int32_t eff_affinity = (affinity_cpus_override > 0) ? affinity_cpus_override : os_affinity;
    if (affinity_cpus_override > 0 && hwi_logical_cpus <= 0) {
        eff_logical = std::max(eff_logical, eff_affinity);
    }

    uint64_t det_avail = 0, det_total = 0;
    if (avail_mem_override > 0 || total_mem_override > 0) {
        det_avail = avail_mem_override;
        det_total = total_mem_override;
    } else {
        detect_os_memory(det_avail, det_total);
    }

    std::string_view bid(out_budget->backend_id);
    int32_t target = 1;
    if (bid == ZLAF_BACKEND_V6_POTATO) {
        target = 1;
    } else if (bid == ZLAF_BACKEND_V6_STANDARD) {
        target = 8;
    } else if (bid == ZLAF_BACKEND_V6_HIGH) {
        target = std::max<int32_t>(1, eff_logical / 2);
    } else if (bid == ZLAF_BACKEND_V6_EXPERIMENTAL || bid == ZLAF_BACKEND_CLASSIC) {
        target = std::max<int32_t>(1, eff_logical);
    }

    int32_t cpu_cap = std::max<int32_t>(1, eff_affinity);
    int32_t mem_cap = 1;
    std::string mem_reason = "ram_ok";
    if (det_total > 0 && det_total < MIN_TOTAL_RAM_BYTES) {
        mem_cap = 1;
        mem_reason = "low_total_ram";
    } else if (det_avail > 0) {
        if (det_avail < MAIN_RESERVE_BYTES + PER_WORKER_BYTES) {
            mem_cap = 1;
            mem_reason = "low_avail_ram";
        } else {
            uint64_t slots = (det_avail - MAIN_RESERVE_BYTES) / PER_WORKER_BYTES;
            mem_cap = static_cast<int32_t>(std::min<uint64_t>(slots, 256ULL));
            mem_cap = std::max<int32_t>(1, mem_cap);
        }
    } else {
        mem_cap = (bid == ZLAF_BACKEND_V6_POTATO) ? 1 : 8;
        mem_reason = "unknown_ram_conservative";
    }

    int32_t hw_cap = (bid == ZLAF_BACKEND_V6_POTATO) ? 1 : std::max<int32_t>(1, std::min({target, cpu_cap, mem_cap}));

    std::string reasons;
    auto add_reason = [&reasons](std::string_view r) {
        if (!reasons.empty()) reasons += ",";
        reasons += r;
    };
    if (cpu_cap < target) add_reason("cpu_affinity");
    if (mem_cap < target) add_reason(mem_reason != "ram_ok" ? mem_reason : "avail_ram");

    int32_t chosen = hw_cap;
    if (max_workers_override > 0 && bid != ZLAF_BACKEND_V6_POTATO) {
        chosen = std::max<int32_t>(1, std::min(max_workers_override, hw_cap));
        if (chosen < target && max_workers_override < hw_cap) {
            add_reason("override");
        }
    }

    out_budget->logical_cpus = eff_logical;
    out_budget->affinity_cpus = eff_affinity;
    out_budget->avail_memory_bytes = det_avail;
    out_budget->total_memory_bytes = det_total;
    out_budget->target_workers = target;
    out_budget->cpu_cap = cpu_cap;
    out_budget->memory_cap = mem_cap;
    out_budget->effective_workers = chosen;
    out_budget->clamped = (chosen < target) ? 1 : 0;
    copy_cstr(out_budget->clamp_reason, sizeof(out_budget->clamp_reason), reasons);
    return ZLAF_OK;
}

} // extern "C"
