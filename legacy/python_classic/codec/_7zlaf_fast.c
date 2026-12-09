#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#define FAST_EXPORT __declspec(dllexport)
#else
#include <pthread.h>
#define FAST_EXPORT
#endif

FAST_EXPORT int fast_decode_leb128(
    const uint8_t *data,
    size_t data_len,
    uint64_t *out,
    size_t count
) {
    size_t pos = 0;
    for (size_t i = 0; i < count; i++) {
        uint64_t val = 0;
        uint32_t shift = 0;
        for (;;) {
            if (pos >= data_len) return -1;
            uint8_t b = data[pos++];
            val |= ((uint64_t)(b & 0x7Fu)) << shift;
            if (!(b & 0x80u)) break;
            shift += 7;
            if (shift >= 64) return -2;
        }
        out[i] = val;
    }
    return 0;
}

static inline uint64_t read_q_symbol(const uint8_t *q_packed, size_t idx, int emode) {
    if (emode == 3) {
        return (uint64_t)((q_packed[idx >> 2] >> ((idx & 3u) << 1)) & 0x03u);
    } else if (emode == 1) {
        return (uint64_t)((q_packed[idx >> 1] >> ((idx & 1u) << 2)) & 0x0Fu);
    }
    return (uint64_t)q_packed[idx];
}

/* Fused Crumb/Nibble/Byte quotient unpack + inline LEB128 escape + k-bit remainder + inverse ZigZag */
FAST_EXPORT int fast_unpack_rice_to_res(
    int emode,
    const uint8_t *q_packed,
    size_t q_packed_len,
    const uint8_t *esc_raw,
    size_t esc_len,
    const uint8_t *rem_raw,
    size_t rem_len,
    const uint16_t *part_lens,
    const uint8_t *all_k,
    size_t n_parts,
    size_t total_res,
    volatile int *cancel_flag,
    int64_t *ares_out
) {
    const uint64_t ecap = (emode == 3) ? 3ULL : ((emode == 1) ? 15ULL : 255ULL);
    size_t epos = 0;
    size_t rpos = 0;
    size_t qpos = 0;

    for (size_t i = 0; i < n_parts; i++) {
        if ((i & 63u) == 0 && cancel_flag && *cancel_flag) return -99;
        const size_t L = (size_t)part_lens[i];
        const uint32_t k = (uint32_t)all_k[i];
        if (qpos + L > total_res) return -1;

        if (k == 0) {
            for (size_t s = 0; s < L; s++) {
                size_t idx = qpos + s;
                uint64_t q = read_q_symbol(q_packed, idx, emode);
                if (q == ecap) {
                    uint64_t add = 0; uint32_t sh = 0;
                    for (;;) {
                        if (epos >= esc_len) return -3;
                        uint8_t b = esc_raw[epos++];
                        add |= ((uint64_t)(b & 0x7Fu)) << sh;
                        if (!(b & 0x80u)) break;
                        sh += 7;
                    }
                    q += add;
                }
                ares_out[idx] = (int64_t)(q >> 1) ^ -(int64_t)(q & 1ULL);
            }
        } else if (k == 8) {
            if (rpos + L > rem_len) return -2;
            const uint8_t *p = rem_raw + rpos;
            for (size_t s = 0; s < L; s++) {
                size_t idx = qpos + s;
                uint64_t q = read_q_symbol(q_packed, idx, emode);
                if (q == ecap) {
                    uint64_t add = 0; uint32_t sh = 0;
                    for (;;) {
                        if (epos >= esc_len) return -3;
                        uint8_t b = esc_raw[epos++];
                        add |= ((uint64_t)(b & 0x7Fu)) << sh;
                        if (!(b & 0x80u)) break;
                        sh += 7;
                    }
                    q += add;
                }
                uint64_t z = (q << 8) | (uint64_t)p[s];
                ares_out[idx] = (int64_t)(z >> 1) ^ -(int64_t)(z & 1ULL);
            }
            rpos += L;
        } else if (k == 16) {
            if (rpos + L * 2 > rem_len) return -2;
            const uint8_t *p = rem_raw + rpos;
            for (size_t s = 0; s < L; s++) {
                size_t idx = qpos + s;
                uint64_t q = read_q_symbol(q_packed, idx, emode);
                if (q == ecap) {
                    uint64_t add = 0; uint32_t sh = 0;
                    for (;;) {
                        if (epos >= esc_len) return -3;
                        uint8_t b = esc_raw[epos++];
                        add |= ((uint64_t)(b & 0x7Fu)) << sh;
                        if (!(b & 0x80u)) break;
                        sh += 7;
                    }
                    q += add;
                }
                uint64_t rem = (uint64_t)p[2 * s] | ((uint64_t)p[2 * s + 1] << 8);
                uint64_t z = (q << 16) | rem;
                ares_out[idx] = (int64_t)(z >> 1) ^ -(int64_t)(z & 1ULL);
            }
            rpos += L * 2;
        } else {
            size_t nb = (L * (size_t)k + 7u) >> 3;
            if (rpos + nb > rem_len) return -2;
            const uint8_t *p = rem_raw + rpos;
            uint64_t bitbuf = 0;
            uint32_t bitcnt = 0;
            size_t bpos = 0;
            const uint64_t mask = (1ULL << k) - 1ULL;
            for (size_t s = 0; s < L; s++) {
                size_t idx = qpos + s;
                uint64_t q = read_q_symbol(q_packed, idx, emode);
                if (q == ecap) {
                    uint64_t add = 0; uint32_t sh = 0;
                    for (;;) {
                        if (epos >= esc_len) return -3;
                        uint8_t b = esc_raw[epos++];
                        add |= ((uint64_t)(b & 0x7Fu)) << sh;
                        if (!(b & 0x80u)) break;
                        sh += 7;
                    }
                    q += add;
                }
                while (bitcnt < k && bpos < nb) {
                    bitbuf |= ((uint64_t)p[bpos++]) << bitcnt;
                    bitcnt += 8;
                }
                uint64_t rem = bitbuf & mask;
                bitbuf >>= k;
                bitcnt -= k;
                uint64_t z = (q << k) | rem;
                ares_out[idx] = (int64_t)(z >> 1) ^ -(int64_t)(z & 1ULL);
            }
            rpos += nb;
        }
        qpos += L;
    }
    (void)q_packed_len;
    return 0;
}

static inline void lms_decode_inplace(
    int64_t * restrict buf,
    int n,
    int taps,
    int shift,
    int64_t * restrict X,
    int8_t * restrict SX
) {
    int16_t w[64];
    memset(w, 0, (size_t)taps * sizeof(int16_t));
    memset(X, 0, (size_t)taps * sizeof(int64_t));
    memset(SX, 0, (size_t)taps * sizeof(int8_t));

    for (int t = 0; t < n; t++) {
        const int64_t * restrict xp = X + t;
        const int8_t * restrict sxp = SX + t;
        int64_t pred = 0;
        for (int k = 0; k < taps; k++) {
            pred += (int64_t)w[k] * xp[k];
        }
        int64_t e_t = buf[t];
        int64_t r_t = e_t + (pred >> shift);
        buf[t] = r_t;

        if (e_t > 0) {
            for (int k = 0; k < taps; k++) {
                int16_t nw = (int16_t)(w[k] + (int16_t)sxp[k]);
                if (nw > 8192) nw = 8192;
                else if (nw < -8192) nw = -8192;
                w[k] = nw;
            }
        } else if (e_t < 0) {
            for (int k = 0; k < taps; k++) {
                int16_t nw = (int16_t)(w[k] - (int16_t)sxp[k]);
                if (nw > 8192) nw = 8192;
                else if (nw < -8192) nw = -8192;
                w[k] = nw;
            }
        }
        X[taps + t] = r_t;
        SX[taps + t] = (int8_t)((r_t > 0) ? 1 : ((r_t < 0) ? -1 : 0));
    }
}

static inline void write_pcm_sample(uint8_t *dst, int64_t val, int sw) {
    if (sw == 2) {
        uint16_t u = (uint16_t)(int16_t)val;
        dst[0] = (uint8_t)(u & 0xFFu);
        dst[1] = (uint8_t)((u >> 8) & 0xFFu);
    } else if (sw == 3) {
        uint32_t u = (uint32_t)val;
        dst[0] = (uint8_t)(u & 0xFFu);
        dst[1] = (uint8_t)((u >> 8) & 0xFFu);
        dst[2] = (uint8_t)((u >> 16) & 0xFFu);
    } else if (sw == 1) {
        dst[0] = (uint8_t)(val + 128);
    } else if (sw == 4) {
        uint32_t u = (uint32_t)(int32_t)val;
        dst[0] = (uint8_t)(u & 0xFFu);
        dst[1] = (uint8_t)((u >> 8) & 0xFFu);
        dst[2] = (uint8_t)((u >> 16) & 0xFFu);
        dst[3] = (uint8_t)((u >> 24) & 0xFFu);
    }
}

typedef struct {
    int32_t b_start;
    int32_t b_end;
    int32_t channels;
    int32_t sw;
    int32_t crad;
    int32_t ctaps;
    const uint16_t *blens;
    const uint8_t *smodes;
    const uint8_t *od;
    const uint8_t *sh;
    const uint8_t *lmodes;
    const int16_t *scfs;
    const int16_t *ccfs;
    const int64_t *awarm;
    const int64_t *ares;
    const size_t *frame_off;
    const size_t *s_off;
    const int64_t *c_off;
    const size_t *w_off;
    const size_t *r_off;
    volatile int *cancel_flag;
    uint8_t *pcm_out;
    int status;
} DecodeV5Job;

static void *decode_v5_worker(void *arg) {
    DecodeV5Job *job = (DecodeV5Job *)arg;
    const int ch = job->channels;
    const int sw = job->sw;
    const int crad = job->crad;
    const int ctaps = job->ctaps;

    int max_blen = 0;
    for (int32_t b = job->b_start; b < job->b_end; b++) {
        if ((int)job->blens[b] > max_blen) max_blen = (int)job->blens[b];
    }
    if (max_blen <= 0) return NULL;

    int64_t *res_buf = (int64_t *)malloc((size_t)max_blen * sizeof(int64_t));
    int64_t *ch_buf = (int64_t *)malloc((size_t)ch * (size_t)max_blen * sizeof(int64_t));
    int64_t *c0_pad = (int64_t *)malloc((size_t)(max_blen + 2 * crad + 4) * sizeof(int64_t));
    int64_t *lms_x = (int64_t *)malloc((size_t)(max_blen + 64) * sizeof(int64_t));
    int8_t *lms_sx = (int8_t *)malloc((size_t)(max_blen + 64) * sizeof(int8_t));
    if (!res_buf || !ch_buf || !c0_pad || !lms_x || !lms_sx) {
        free(res_buf); free(ch_buf); free(c0_pad); free(lms_x); free(lms_sx);
        job->status = -10;
        return NULL;
    }

    int16_t qs_rev[256];

    for (int32_t b = job->b_start; b < job->b_end; b++) {
        if (job->cancel_flag && *job->cancel_flag) {
            job->status = -99;
            break;
        }
        const int blen = (int)job->blens[b];
        for (int c = 0; c < ch; c++) {
            const size_t idx = (size_t)b * (size_t)ch + (size_t)c;
            const int o = (int)job->od[idx];
            const int shift = (int)job->sh[idx];
            const int lm = (int)job->lmodes[idx];
            const int n_res = blen - o;
            int64_t * restrict x = ch_buf + (size_t)c * (size_t)blen;

            if (n_res > 0) {
                memcpy(res_buf, job->ares + job->r_off[idx], (size_t)n_res * sizeof(int64_t));
                switch (lm) {
                    case 1: lms_decode_inplace(res_buf, n_res, 16, 10, lms_x, lms_sx); break;
                    case 2: lms_decode_inplace(res_buf, n_res, 16, 8,  lms_x, lms_sx); break;
                    case 3: lms_decode_inplace(res_buf, n_res, 32, 9,  lms_x, lms_sx); break;
                    case 4: lms_decode_inplace(res_buf, n_res, 64, 10, lms_x, lms_sx); break;
                    case 5: lms_decode_inplace(res_buf, n_res, 64, 8,  lms_x, lms_sx); break;
                    case 6:
                        lms_decode_inplace(res_buf, n_res, 64, 10, lms_x, lms_sx);
                        lms_decode_inplace(res_buf, n_res, 16, 10, lms_x, lms_sx);
                        break;
                    case 7:
                        lms_decode_inplace(res_buf, n_res, 64, 9,  lms_x, lms_sx);
                        lms_decode_inplace(res_buf, n_res, 16, 8,  lms_x, lms_sx);
                        break;
                    default: break;
                }
            }

            if (o > 0) {
                memcpy(x, job->awarm + job->w_off[idx], (size_t)o * sizeof(int64_t));
                const int16_t *qs = job->scfs + job->s_off[idx];
                for (int k = 0; k < o; k++) {
                    qs_rev[k] = qs[o - 1 - k];
                }
            }

            const int64_t co = job->c_off[idx];
            if (c == 1 && co >= 0 && ctaps > 0) {
                const int16_t * restrict qc = job->ccfs + (size_t)co;
                memset(c0_pad, 0, (size_t)crad * sizeof(int64_t));
                memcpy(c0_pad + crad, ch_buf, (size_t)blen * sizeof(int64_t));
                memset(c0_pad + crad + blen, 0, (size_t)crad * sizeof(int64_t));

                if (o > 0) {
                    for (int t = o; t < blen; t++) {
                        int64_t acc = 0;
                        const int64_t * restrict xp = x + (t - o);
                        for (int j = 0; j < o; j++) {
                            acc += (int64_t)qs_rev[j] * xp[j];
                        }
                        const int64_t * restrict cp = c0_pad + t;
                        for (int j = 0; j < ctaps; j++) {
                            acc += (int64_t)qc[j] * cp[j];
                        }
                        x[t] = res_buf[t - o] + (acc >> shift);
                    }
                } else {
                    for (int t = 0; t < blen; t++) {
                        int64_t acc = 0;
                        const int64_t * restrict cp = c0_pad + t;
                        for (int j = 0; j < ctaps; j++) {
                            acc += (int64_t)qc[j] * cp[j];
                        }
                        x[t] = res_buf[t] + (acc >> shift);
                    }
                }
            } else if (o > 0) {
                for (int t = o; t < blen; t++) {
                    int64_t acc = 0;
                    const int64_t * restrict xp = x + (t - o);
                    for (int j = 0; j < o; j++) {
                        acc += (int64_t)qs_rev[j] * xp[j];
                    }
                    x[t] = res_buf[t - o] + (acc >> shift);
                }
            } else if (n_res > 0) {
                memcpy(x, res_buf, (size_t)blen * sizeof(int64_t));
            }
        }

        uint8_t *dst = job->pcm_out + job->frame_off[b] * (size_t)ch * (size_t)sw;
        if (ch == 2) {
            const int64_t *c0 = ch_buf;
            const int64_t *c1 = ch_buf + blen;
            const uint8_t sm = job->smodes[b];
            if (sw == 2) {
                int16_t *dst16 = (int16_t *)dst;
                if (sm == 3) {
                    for (int t = 0; t < blen; t++) {
                        int64_t s_val = c1[t];
                        int64_t R = c0[t] - (s_val >> 1);
                        dst16[2 * t] = (int16_t)(R + s_val);
                        dst16[2 * t + 1] = (int16_t)R;
                    }
                } else if (sm == 2) {
                    for (int t = 0; t < blen; t++) {
                        dst16[2 * t] = (int16_t)c1[t];
                        dst16[2 * t + 1] = (int16_t)c0[t];
                    }
                } else {
                    for (int t = 0; t < blen; t++) {
                        dst16[2 * t] = (int16_t)c0[t];
                        dst16[2 * t + 1] = (int16_t)c1[t];
                    }
                }
            } else {
                for (int t = 0; t < blen; t++) {
                    int64_t L, R;
                    if (sm == 3) {
                        R = c0[t] - (c1[t] >> 1);
                        L = R + c1[t];
                    } else if (sm == 2) {
                        L = c1[t]; R = c0[t];
                    } else {
                        L = c0[t]; R = c1[t];
                    }
                    write_pcm_sample(dst, L, sw); dst += sw;
                    write_pcm_sample(dst, R, sw); dst += sw;
                }
            }
        } else {
            for (int t = 0; t < blen; t++) {
                for (int c = 0; c < ch; c++) {
                    write_pcm_sample(dst, ch_buf[(size_t)c * (size_t)blen + (size_t)t], sw);
                    dst += sw;
                }
            }
        }
    }

    free(res_buf); free(ch_buf); free(c0_pad); free(lms_x); free(lms_sx);
    return NULL;
}

#ifdef _WIN32
static unsigned __stdcall decode_v5_windows_worker(void *arg) {
    decode_v5_worker(arg);
    return 0;
}
#endif

FAST_EXPORT int fast_decode_v5_all(
    int32_t num_blocks,
    int32_t channels,
    int32_t sw,
    int32_t crad,
    int32_t n_threads,
    const uint16_t *blens,
    const uint8_t *smodes,
    const uint8_t *od,
    const uint8_t *sh,
    const uint8_t *hc,
    const uint8_t *lmodes,
    const int16_t *scfs,
    const int16_t *ccfs,
    const int64_t *awarm,
    const int64_t *ares,
    volatile int *cancel_flag,
    uint8_t *pcm_out
) {
    if (num_blocks <= 0 || channels <= 0) return 0;
    const size_t tch = (size_t)num_blocks * (size_t)channels;
    const int32_t ctaps = (crad > 0) ? (2 * crad + 1) : 0;

    size_t *frame_off = (size_t *)malloc((size_t)num_blocks * sizeof(size_t));
    size_t *s_off = (size_t *)malloc(tch * sizeof(size_t));
    int64_t *c_off = (int64_t *)malloc(tch * sizeof(int64_t));
    size_t *w_off = (size_t *)malloc(tch * sizeof(size_t));
    size_t *r_off = (size_t *)malloc(tch * sizeof(size_t));
    if (!frame_off || !s_off || !c_off || !w_off || !r_off) {
        free(frame_off); free(s_off); free(c_off); free(w_off); free(r_off);
        return -1;
    }

    size_t fp = 0, sp = 0, cp = 0, wp = 0;
    for (int32_t b = 0; b < num_blocks; b++) {
        frame_off[b] = fp;
        fp += (size_t)blens[b];
        for (int32_t c = 0; c < channels; c++) {
            size_t idx = (size_t)b * (size_t)channels + (size_t)c;
            size_t o = (size_t)od[idx];
            s_off[idx] = sp; sp += o;
            w_off[idx] = wp; wp += o;
            if (hc[idx] && ctaps > 0) {
                c_off[idx] = (int64_t)cp;
                cp += (size_t)ctaps;
            } else {
                c_off[idx] = -1;
            }
        }
    }
    size_t rp = 0;
    for (int32_t c = 0; c < channels; c++) {
        for (int32_t b = 0; b < num_blocks; b++) {
            size_t idx = (size_t)b * (size_t)channels + (size_t)c;
            size_t nr = (size_t)blens[b] - (size_t)od[idx];
            r_off[idx] = rp;
            rp += nr;
        }
    }

    if (n_threads < 1) n_threads = 1;
    if (n_threads > 16) n_threads = 16;
    if (n_threads > num_blocks) n_threads = num_blocks;

    DecodeV5Job jobs[16];
#ifdef _WIN32
    HANDLE tids[16];
#else
    pthread_t tids[16];
#endif
    int started[16] = {0};
    for (int t = 0; t < n_threads; t++) {
        jobs[t].b_start = (int32_t)(((int64_t)t * num_blocks) / n_threads);
        jobs[t].b_end = (int32_t)(((int64_t)(t + 1) * num_blocks) / n_threads);
        jobs[t].channels = channels;
        jobs[t].sw = sw;
        jobs[t].crad = crad;
        jobs[t].ctaps = ctaps;
        jobs[t].blens = blens;
        jobs[t].smodes = smodes;
        jobs[t].od = od;
        jobs[t].sh = sh;
        jobs[t].lmodes = lmodes;
        jobs[t].scfs = scfs;
        jobs[t].ccfs = ccfs;
        jobs[t].awarm = awarm;
        jobs[t].ares = ares;
        jobs[t].frame_off = frame_off;
        jobs[t].s_off = s_off;
        jobs[t].c_off = c_off;
        jobs[t].w_off = w_off;
        jobs[t].r_off = r_off;
        jobs[t].cancel_flag = cancel_flag;
        jobs[t].pcm_out = pcm_out;
        jobs[t].status = 0;
    }

    if (n_threads == 1) {
        decode_v5_worker(&jobs[0]);
    } else {
        for (int t = 0; t < n_threads; t++) {
#ifdef _WIN32
            tids[t] = (HANDLE)_beginthreadex(NULL, 0, decode_v5_windows_worker, &jobs[t], 0, NULL);
            started[t] = tids[t] != NULL;
#else
            started[t] = pthread_create(&tids[t], NULL, decode_v5_worker, &jobs[t]) == 0;
#endif
            if (!started[t]) decode_v5_worker(&jobs[t]);
        }
        for (int t = 0; t < n_threads; t++) {
            if (!started[t]) continue;
#ifdef _WIN32
            WaitForSingleObject(tids[t], INFINITE);
            CloseHandle(tids[t]);
#else
            pthread_join(tids[t], NULL);
#endif
        }
    }

    int rc = 0;
    for (int t = 0; t < n_threads; t++) {
        if (jobs[t].status != 0) rc = jobs[t].status;
    }

    free(frame_off); free(s_off); free(c_off); free(w_off); free(r_off);
    return rc;
}
