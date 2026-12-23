// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

//! Isolated MPL-2.0 JNI wrapper around pure-Rust `symphonia` (`0.5.5`).
//!
//! Exposes native methods for `com.github.tenpandabnm.zlafplayer.decoder.SymphoniaJniBridge`.
//! All FFI entry points are wrapped in `std::panic::catch_unwind` (with `panic = "unwind"`)
//! so malformed or corrupt audio streams never abort the host Android process.

use std::io::{self, Read, Seek, SeekFrom};
use std::panic::{catch_unwind, AssertUnwindSafe};

use jni::objects::{JByteBuffer, JClass, JString};
use jni::sys::{jint, jlong, jlongArray, jstring};
use jni::JNIEnv;

use symphonia::core::audio::{SampleBuffer, SignalSpec};
use symphonia::core::codecs::{CodecParameters, Decoder, DecoderOptions, CODEC_TYPE_NULL};
use symphonia::core::errors::Error as SymphoniaError;
use symphonia::core::formats::{FormatOptions, FormatReader, SeekMode, SeekTo};
use symphonia::core::io::{MediaSource, MediaSourceStream, MediaSourceStreamOptions};
use symphonia::core::meta::MetadataOptions;
use symphonia::core::probe::Hint;
use symphonia::core::sample::SampleFormat;
use symphonia::core::units::{Time, TimeBase};

/// Android `AudioFormat.ENCODING_PCM_16BIT`.
pub const ENCODING_PCM_16BIT: i32 = 2;
/// Android `AudioFormat.ENCODING_PCM_FLOAT`.
pub const ENCODING_PCM_FLOAT: i32 = 4;

/// JNI error codes (negative values for `nativeDecodeInto` and `nativeSeekFrame`).
pub const ERR_INVALID_HANDLE: i32 = -1;
pub const ERR_INVALID_ARG: i32 = -2;
pub const ERR_DECODE_OR_IO: i32 = -3;
pub const ERR_SEEK: i32 = -4;
pub const ERR_PANIC: i32 = -5;

/// Maximum consecutive recoverable packet decode errors before failing the stream.
const MAX_CONSECUTIVE_DECODE_ERRORS: u32 = 16;

/// Random-access `MediaSource` backed by a duplicated OS file descriptor and
/// 64-bit positional reads (`pread64` on Android/Linux so >2 GiB files work on
/// 32-bit ARMv7 and x86 Android 8.0 AOSP API 26).
pub struct Pread64MediaSource {
    #[cfg(unix)]
    fd: std::os::unix::io::RawFd,
    #[cfg(not(unix))]
    file: std::fs::File,
    base_offset: u64,
    length: u64,
    pos: u64,
}

#[cfg(unix)]
impl Pread64MediaSource {
    /// Duplicates `orig_fd` and binds a bounded read view `[offset, offset + length)`.
    /// If `length == 0` (or negative at the JNI boundary, passed as `None`), the
    /// length is computed from `lseek64(dup_fd, 0, SEEK_END) - offset`.
    pub fn from_dup_fd(orig_fd: std::os::unix::io::RawFd, offset: u64, length: Option<u64>) -> io::Result<Self> {
        if orig_fd < 0 {
            return Err(io::Error::new(io::ErrorKind::InvalidInput, "negative file descriptor"));
        }
        // SAFETY: `dup` is safe on any integer fd; errors return -1 with errno set.
        let dup_fd = unsafe { libc::dup(orig_fd) };
        if dup_fd < 0 {
            return Err(io::Error::last_os_error());
        }

        // Compute file size using 64-bit offsets so >2 GiB files work on 32-bit Android API 26.
        let resolved_len = match length {
            Some(len) => {
                if offset.checked_add(len).map_or(true, |end| end > i64::MAX as u64) {
                    unsafe { libc::close(dup_fd) };
                    return Err(io::Error::new(io::ErrorKind::InvalidInput, "range exceeds off64_t"));
                }
                len
            }
            None => {
                let end = seek_end_64(dup_fd);
                match end {
                    Ok(size) => {
                        if offset > size {
                            unsafe { libc::close(dup_fd) };
                            return Err(io::Error::new(io::ErrorKind::InvalidInput, "offset beyond EOF"));
                        }
                        size - offset
                    }
                    Err(e) => {
                        unsafe { libc::close(dup_fd) };
                        return Err(e);
                    }
                }
            }
        };

        Ok(Self {
            fd: dup_fd,
            base_offset: offset,
            length: resolved_len,
            pos: 0,
        })
    }
}

#[cfg(unix)]
fn seek_end_64(fd: std::os::unix::io::RawFd) -> io::Result<u64> {
    #[cfg(any(target_os = "android", target_os = "linux"))]
    let end = unsafe { libc::lseek64(fd, 0, libc::SEEK_END) };
    #[cfg(not(any(target_os = "android", target_os = "linux")))]
    let end = unsafe { libc::lseek(fd, 0, libc::SEEK_END) };

    if end < 0 {
        Err(io::Error::last_os_error())
    } else {
        Ok(end as u64)
    }
}

#[cfg(unix)]
impl Drop for Pread64MediaSource {
    fn drop(&mut self) {
        if self.fd >= 0 {
            // SAFETY: We exclusively own `self.fd` obtained from `libc::dup`.
            unsafe { libc::close(self.fd) };
            self.fd = -1;
        }
    }
}

#[cfg(not(unix))]
impl Pread64MediaSource {
    /// Host (Windows) fallback duplicating a `std::fs::File` handle and using
    /// positional `seek_read` (equivalent semantics to `pread64`).
    pub fn from_file_range(file: std::fs::File, offset: u64, length: Option<u64>) -> io::Result<Self> {
        let cloned = file.try_clone()?;
        let file_len = cloned.metadata()?.len();
        if offset > file_len {
            return Err(io::Error::new(io::ErrorKind::InvalidInput, "offset beyond EOF"));
        }
        let resolved_len = match length {
            Some(len) => {
                if offset.checked_add(len).map_or(true, |end| end > i64::MAX as u64) {
                    return Err(io::Error::new(io::ErrorKind::InvalidInput, "range exceeds i64::MAX"));
                }
                len.min(file_len - offset)
            }
            None => file_len - offset,
        };
        Ok(Self {
            file: cloned,
            base_offset: offset,
            length: resolved_len,
            pos: 0,
        })
    }
}

impl Read for Pread64MediaSource {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        if buf.is_empty() || self.pos >= self.length {
            return Ok(0);
        }
        let remaining = (self.length - self.pos) as usize;
        let to_read = buf.len().min(remaining);
        let abs_offset = self
            .base_offset
            .checked_add(self.pos)
            .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "offset overflow"))?;

        #[cfg(unix)]
        {
            if abs_offset > i64::MAX as u64 {
                return Err(io::Error::new(io::ErrorKind::InvalidInput, "offset exceeds off64_t"));
            }
            loop {
                #[cfg(any(target_os = "android", target_os = "linux"))]
                let n = unsafe {
                    libc::pread64(
                        self.fd,
                        buf.as_mut_ptr() as *mut libc::c_void,
                        to_read,
                        abs_offset as libc::off64_t,
                    )
                };
                #[cfg(not(any(target_os = "android", target_os = "linux")))]
                let n = unsafe {
                    libc::pread(
                        self.fd,
                        buf.as_mut_ptr() as *mut libc::c_void,
                        to_read,
                        abs_offset as libc::off_t,
                    )
                };
                if n < 0 {
                    let err = io::Error::last_os_error();
                    if err.kind() == io::ErrorKind::Interrupted {
                        continue;
                    }
                    return Err(err);
                }
                let got = n as usize;
                self.pos = self.pos.saturating_add(got as u64);
                return Ok(got);
            }
        }

        #[cfg(windows)]
        {
            use std::os::windows::fs::FileExt;
            let got = self.file.seek_read(&mut buf[..to_read], abs_offset)?;
            self.pos = self.pos.saturating_add(got as u64);
            Ok(got)
        }
    }
}

impl Seek for Pread64MediaSource {
    fn seek(&mut self, style: SeekFrom) -> io::Result<u64> {
        let new_pos: Option<u64> = match style {
            SeekFrom::Start(p) => Some(p),
            SeekFrom::End(delta) => checked_add_i64(self.length, delta),
            SeekFrom::Current(delta) => checked_add_i64(self.pos, delta),
        };
        match new_pos {
            Some(p) if self.base_offset.checked_add(p).map_or(false, |abs| abs <= i64::MAX as u64) => {
                self.pos = p;
                Ok(p)
            }
            _ => Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "invalid seek to a negative or overflowing position",
            )),
        }
    }
}

impl MediaSource for Pread64MediaSource {
    fn is_seekable(&self) -> bool {
        true
    }

    fn byte_len(&self) -> Option<u64> {
        Some(self.length)
    }
}

fn checked_add_i64(base: u64, delta: i64) -> Option<u64> {
    if delta >= 0 {
        base.checked_add(delta as u64)
    } else {
        base.checked_sub(delta.unsigned_abs())
    }
}

/// Decoded stream metadata returned to Kotlin.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct StreamInfo {
    pub sample_rate: i64,
    pub channels: i64,
    pub bits_per_sample: i64,
    /// Total frame count if known, otherwise `-1`.
    pub total_frames: i64,
    /// `2` = `ENCODING_PCM_16BIT` (`i16`), `4` = `ENCODING_PCM_FLOAT` (`f32`).
    pub encoding_type: i32,
}

/// Active Symphonia demuxer + decoder session.
pub struct SymphoniaSession {
    format: Box<dyn FormatReader>,
    decoder: Box<dyn Decoder>,
    track_id: u32,
    time_base: Option<TimeBase>,
    info: StreamInfo,
    codec_name: String,
    sample_buf_i16: Option<SampleBuffer<i16>>,
    sample_buf_f32: Option<SampleBuffer<f32>>,
    pending_pcm: Vec<u8>,
    pending_pos: usize,
    eof: bool,
    current_frame: u64,
    skip_frames_until: Option<u64>,
}

fn derive_bits_per_sample(params: &CodecParameters) -> u32 {
    if let Some(bps) = params.bits_per_sample {
        if bps > 0 {
            return bps;
        }
    }
    if let Some(bps) = params.bits_per_coded_sample {
        if bps > 0 {
            return bps;
        }
    }
    match params.sample_format {
        Some(SampleFormat::U8) | Some(SampleFormat::S8) => 8,
        Some(SampleFormat::U16) | Some(SampleFormat::S16) => 16,
        Some(SampleFormat::U24) | Some(SampleFormat::S24) => 24,
        Some(SampleFormat::U32) | Some(SampleFormat::S32) | Some(SampleFormat::F32) | Some(SampleFormat::F64) => 32,
        None => 16,
    }
}

fn codec_display_name(params: &CodecParameters) -> String {
    if let Some(desc) = symphonia::default::get_codecs().get_codec(params.codec) {
        if !desc.short_name.is_empty() {
            return desc.short_name.to_string();
        }
        if !desc.long_name.is_empty() {
            return desc.long_name.to_string();
        }
    }
    format!("codec-{}", params.codec)
}

fn mime_to_hint(mime_hint: Option<&str>) -> Hint {
    let mut hint = Hint::new();
    let Some(raw) = mime_hint else {
        return hint;
    };
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return hint;
    }
    hint.mime_type(trimmed);
    let lower = trimmed.to_ascii_lowercase();
    match lower.as_str() {
        "audio/flac" | "audio/x-flac" => {
            hint.with_extension("flac");
        }
        "audio/mpeg" | "audio/mp3" => {
            hint.with_extension("mp3");
        }
        "audio/aac" | "audio/aacp" | "audio/adts" => {
            hint.with_extension("aac");
        }
        "audio/mp4" | "audio/x-m4a" | "audio/m4a" | "audio/alac" => {
            hint.with_extension("m4a");
        }
        "audio/ogg" | "application/ogg" | "audio/vorbis" => {
            hint.with_extension("ogg");
        }
        "audio/wav" | "audio/x-wav" | "audio/wave" => {
            hint.with_extension("wav");
        }
        "audio/aiff" | "audio/x-aiff" => {
            hint.with_extension("aiff");
        }
        _ => {}
    }
    hint
}

fn ts_to_frame(ts: u64, time_base: Option<TimeBase>, sample_rate: u32) -> u64 {
    if sample_rate == 0 {
        return ts;
    }
    match time_base {
        Some(tb) if tb.numer > 0 && tb.denom > 0 => {
            let t = tb.calc_time(ts);
            let whole = t.seconds.saturating_mul(sample_rate as u64);
            let frac = (t.frac * sample_rate as f64).round().max(0.0) as u64;
            whole.saturating_add(frac)
        }
        _ => ts,
    }
}

fn frame_to_time(frame: u64, sample_rate: u32) -> Time {
    let sr = sample_rate.max(1) as u64;
    let seconds = frame / sr;
    let rem = frame % sr;
    Time::new(seconds, rem as f64 / sr as f64)
}

impl SymphoniaSession {
    /// Probes container and initializes decoder from any `MediaSource`.
    pub fn open(source: Box<dyn MediaSource>, mime_hint: Option<&str>) -> Result<Self, String> {
        let mss = MediaSourceStream::new(source, MediaSourceStreamOptions::default());
        let hint = mime_to_hint(mime_hint);
        let format_opts = FormatOptions {
            enable_gapless: true,
            ..FormatOptions::default()
        };
        let meta_opts = MetadataOptions::default();

        let probed = symphonia::default::get_probe()
            .format(&hint, mss, &format_opts, &meta_opts)
            .map_err(|e| format!("probe failed: {e}"))?;

        let format = probed.format;
        let track = format
            .default_track()
            .or_else(|| {
                format
                    .tracks()
                    .iter()
                    .find(|t| t.codec_params.codec != CODEC_TYPE_NULL)
            })
            .ok_or_else(|| "no supported audio track found".to_string())?;

        if track.codec_params.codec == CODEC_TYPE_NULL {
            return Err("unsupported null codec track".to_string());
        }

        let track_id = track.id;
        let params = track.codec_params.clone();
        let time_base = params.time_base;

        let decoder = symphonia::default::get_codecs()
            .make(&params, &DecoderOptions::default())
            .map_err(|e| format!("decoder creation failed: {e}"))?;

        let sample_rate = params.sample_rate.unwrap_or(0);
        let channels = params.channels.map(|c| c.count() as u32).unwrap_or(0);
        let bits_per_sample = derive_bits_per_sample(&params);
        let encoding_type = if bits_per_sample > 16 {
            ENCODING_PCM_FLOAT
        } else {
            ENCODING_PCM_16BIT
        };
        let total_frames = params
            .n_frames
            .map(|n| n.min(i64::MAX as u64) as i64)
            .unwrap_or(-1);

        let codec_name = codec_display_name(&params);

        Ok(Self {
            format,
            decoder,
            track_id,
            time_base,
            info: StreamInfo {
                sample_rate: sample_rate as i64,
                channels: channels as i64,
                bits_per_sample: bits_per_sample as i64,
                total_frames,
                encoding_type,
            },
            codec_name,
            sample_buf_i16: None,
            sample_buf_f32: None,
            pending_pcm: Vec::new(),
            pending_pos: 0,
            eof: false,
            current_frame: 0,
            skip_frames_until: None,
        })
    }

    pub fn stream_info(&self) -> &StreamInfo {
        &self.info
    }

    pub fn codec_name(&self) -> &str {
        &self.codec_name
    }

    fn bytes_per_sample(&self) -> usize {
        if self.info.encoding_type == ENCODING_PCM_FLOAT {
            4
        } else {
            2
        }
    }

    /// Decodes interleaved little-endian PCM bytes into `out`.
    /// Returns bytes written (`> 0`), `0` on EOF, or negative `ERR_*` on error.
    pub fn decode_into(&mut self, out: &mut [u8]) -> i32 {
        let max_bytes = out.len();
        if max_bytes == 0 {
            return 0;
        }
        let mut written = 0usize;

        while written < max_bytes {
            // Drain any buffered PCM from previous packet first.
            if self.pending_pos < self.pending_pcm.len() {
                let avail = self.pending_pcm.len() - self.pending_pos;
                let frame_bytes = (self.info.channels.max(1) as usize) * self.bytes_per_sample();
                let remaining_space = max_bytes - written;
                if remaining_space < frame_bytes {
                    if written == 0 {
                        return ERR_INVALID_ARG;
                    }
                    break;
                }
                let max_aligned = (remaining_space / frame_bytes) * frame_bytes;
                let copy_len = avail.min(max_aligned);
                out[written..written + copy_len]
                    .copy_from_slice(&self.pending_pcm[self.pending_pos..self.pending_pos + copy_len]);
                self.pending_pos += copy_len;
                written += copy_len;
                self.current_frame = self.current_frame.saturating_add((copy_len / frame_bytes) as u64);
                if self.pending_pos >= self.pending_pcm.len() {
                    self.pending_pcm.clear();
                    self.pending_pos = 0;
                }
                continue;
            }

            if self.eof {
                break;
            }

            // Pull and decode next packet belonging to our track.
            match self.fill_next_packet() {
                Ok(true) => continue,
                Ok(false) => {
                    self.eof = true;
                    break;
                }
                Err(_) => {
                    return if written > 0 {
                        written as i32
                    } else {
                        ERR_DECODE_OR_IO
                    };
                }
            }
        }

        written.min(i32::MAX as usize) as i32
    }

    fn fill_next_packet(&mut self) -> Result<bool, ()> {
        let mut consecutive_errors = 0u32;
        loop {
            let packet = match self.format.next_packet() {
                Ok(pkt) => pkt,
                Err(SymphoniaError::IoError(ref e)) if e.kind() == io::ErrorKind::UnexpectedEof => {
                    return Ok(false);
                }
                Err(SymphoniaError::ResetRequired) => {
                    self.decoder.reset();
                    continue;
                }
                Err(_) => return Err(()),
            };

            if packet.track_id() != self.track_id {
                continue;
            }

            let pkt_ts = packet.ts();
            let decoded = match self.decoder.decode(&packet) {
                Ok(d) => {
                    consecutive_errors = 0;
                    d
                }
                Err(SymphoniaError::DecodeError(_)) => {
                    consecutive_errors += 1;
                    if consecutive_errors >= MAX_CONSECUTIVE_DECODE_ERRORS {
                        return Err(());
                    }
                    continue;
                }
                Err(SymphoniaError::ResetRequired) => {
                    self.decoder.reset();
                    continue;
                }
                Err(SymphoniaError::IoError(ref e)) if e.kind() == io::ErrorKind::UnexpectedEof => {
                    return Ok(false);
                }
                Err(_) => return Err(()),
            };

            let frames = decoded.frames();
            if frames == 0 {
                continue;
            }

            let spec = *decoded.spec();
            let channels = spec.channels.count();
            if channels == 0 {
                continue;
            }

            // Update stream info if the codec only revealed rate/channels after first decode.
            if self.info.sample_rate <= 0 && spec.rate > 0 {
                self.info.sample_rate = spec.rate as i64;
            }
            if self.info.channels <= 0 {
                self.info.channels = channels as i64;
            }

            // Handle accurate-seek trimming.
            let mut skip_frames = 0usize;
            if let Some(target_frame) = self.skip_frames_until {
                let pkt_frame = ts_to_frame(pkt_ts, self.time_base, self.info.sample_rate.max(0) as u32);
                let pkt_end = pkt_frame.saturating_add(frames as u64);
                if pkt_end <= target_frame {
                    continue;
                }
                if pkt_frame < target_frame {
                    skip_frames = (target_frame - pkt_frame) as usize;
                }
                self.current_frame = target_frame;
                self.skip_frames_until = None;
            }

            let cap = decoded.capacity() as u64;
            self.pending_pcm.clear();
            self.pending_pos = 0;

            if self.info.encoding_type == ENCODING_PCM_FLOAT {
                ensure_f32_buf(&mut self.sample_buf_f32, cap, spec);
                let sbuf = self.sample_buf_f32.as_mut().unwrap();
                sbuf.copy_interleaved_ref(decoded);
                let samples = sbuf.samples();
                let start = (skip_frames * channels).min(samples.len());
                self.pending_pcm.reserve((samples.len() - start) * 4);
                for &s in &samples[start..] {
                    self.pending_pcm.extend_from_slice(&s.to_le_bytes());
                }
            } else {
                ensure_i16_buf(&mut self.sample_buf_i16, cap, spec);
                let sbuf = self.sample_buf_i16.as_mut().unwrap();
                sbuf.copy_interleaved_ref(decoded);
                let samples = sbuf.samples();
                let start = (skip_frames * channels).min(samples.len());
                self.pending_pcm.reserve((samples.len() - start) * 2);
                for &s in &samples[start..] {
                    self.pending_pcm.extend_from_slice(&s.to_le_bytes());
                }
            }

            if !self.pending_pcm.is_empty() {
                return Ok(true);
            }
        }
    }

    /// Seeks to `target_frame`. Returns the actual frame position (`>= 0`) or negative `ERR_*`.
    pub fn seek_frame(&mut self, target_frame: i64) -> i64 {
        if target_frame < 0 {
            return ERR_INVALID_ARG as i64;
        }
        let sr = self.info.sample_rate;
        if sr <= 0 {
            return ERR_SEEK as i64;
        }
        let clamped_target = if self.info.total_frames >= 0 {
            target_frame.min(self.info.total_frames) as u64
        } else {
            target_frame as u64
        };

        let seek_to = SeekTo::Time {
            time: frame_to_time(clamped_target, sr as u32),
            track_id: Some(self.track_id),
        };

        match self.format.seek(SeekMode::Accurate, seek_to) {
            Ok(seeked) => {
                self.decoder.reset();
                self.pending_pcm.clear();
                self.pending_pos = 0;
                self.eof = false;
                let actual = ts_to_frame(seeked.actual_ts, self.time_base, sr as u32);
                let required = ts_to_frame(seeked.required_ts, self.time_base, sr as u32);
                if required > actual {
                    self.skip_frames_until = Some(required);
                    self.current_frame = required;
                    required.min(i64::MAX as u64) as i64
                } else {
                    self.skip_frames_until = None;
                    self.current_frame = actual;
                    actual.min(i64::MAX as u64) as i64
                }
            }
            Err(_) => ERR_SEEK as i64,
        }
    }
}

fn ensure_f32_buf(slot: &mut Option<SampleBuffer<f32>>, capacity: u64, spec: SignalSpec) {
    let needs_new = match slot.as_ref() {
        Some(existing) => existing.capacity() < capacity as usize,
        None => true,
    };
    if needs_new {
        *slot = Some(SampleBuffer::<f32>::new(capacity, spec));
    }
}

fn ensure_i16_buf(slot: &mut Option<SampleBuffer<i16>>, capacity: u64, spec: SignalSpec) {
    let needs_new = match slot.as_ref() {
        Some(existing) => existing.capacity() < capacity as usize,
        None => true,
    };
    if needs_new {
        *slot = Some(SampleBuffer::<i16>::new(capacity, spec));
    }
}

fn jstring_to_option(env: &mut JNIEnv, s: JString) -> Option<String> {
    if s.is_null() {
        return None;
    }
    env.get_string(&s).ok().map(|js| js.into())
}

// ---------------------------------------------------------------------------
// JNI entry points for com.github.tenpandabnm.zlafplayer.decoder.SymphoniaJniBridge
// ---------------------------------------------------------------------------

#[no_mangle]
pub extern "system" fn Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeOpenFd(
    mut env: JNIEnv,
    _class: JClass,
    fd: jint,
    offset: jlong,
    length: jlong,
    mime_hint: JString,
) -> jlong {
    let res = catch_unwind(AssertUnwindSafe(|| -> jlong {
        if fd < 0 || offset < 0 {
            return 0;
        }
        let mime = jstring_to_option(&mut env, mime_hint);
        let len_opt = if length > 0 { Some(length as u64) } else { None };

        #[cfg(unix)]
        let source = match Pread64MediaSource::from_dup_fd(fd, offset as u64, len_opt) {
            Ok(s) => s,
            Err(_) => return 0,
        };
        #[cfg(not(unix))]
        {
            let _ = len_opt;
            let _ = mime;
            return 0;
        }

        #[cfg(unix)]
        match SymphoniaSession::open(Box::new(source), mime.as_deref()) {
            Ok(session) => Box::into_raw(Box::new(session)) as jlong,
            Err(_) => 0,
        }
    }));
    res.unwrap_or(0)
}

#[no_mangle]
pub extern "system" fn Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeGetStreamInfo(
    env: JNIEnv,
    _class: JClass,
    handle: jlong,
) -> jlongArray {
    let res = catch_unwind(AssertUnwindSafe(|| -> jlongArray {
        if handle == 0 {
            return std::ptr::null_mut();
        }
        // SAFETY: `handle` must be a live pointer returned by `nativeOpenFd` and not yet closed.
        let session = unsafe { &*(handle as *const SymphoniaSession) };
        let info = session.stream_info();
        let values: [jlong; 5] = [
            info.sample_rate,
            info.channels,
            info.bits_per_sample,
            info.total_frames,
            info.encoding_type as jlong,
        ];
        match env.new_long_array(5) {
            Ok(arr) => {
                if env.set_long_array_region(&arr, 0, &values).is_ok() {
                    arr.into_raw()
                } else {
                    std::ptr::null_mut()
                }
            }
            Err(_) => std::ptr::null_mut(),
        }
    }));
    res.unwrap_or(std::ptr::null_mut())
}

#[no_mangle]
pub extern "system" fn Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeGetCodecName(
    env: JNIEnv,
    _class: JClass,
    handle: jlong,
) -> jstring {
    let res = catch_unwind(AssertUnwindSafe(|| -> jstring {
        if handle == 0 {
            return std::ptr::null_mut();
        }
        // SAFETY: `handle` must be a live pointer returned by `nativeOpenFd` and not yet closed.
        let session = unsafe { &*(handle as *const SymphoniaSession) };
        match env.new_string(session.codec_name()) {
            Ok(s) => s.into_raw(),
            Err(_) => std::ptr::null_mut(),
        }
    }));
    res.unwrap_or(std::ptr::null_mut())
}

#[no_mangle]
pub extern "system" fn Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeDecodeInto(
    env: JNIEnv,
    _class: JClass,
    handle: jlong,
    direct_out: JByteBuffer,
    max_bytes: jint,
) -> jint {
    let res = catch_unwind(AssertUnwindSafe(|| -> jint {
        if handle == 0 {
            return ERR_INVALID_HANDLE;
        }
        if direct_out.is_null() || max_bytes < 0 {
            return ERR_INVALID_ARG;
        }
        if max_bytes == 0 {
            return 0;
        }
        let ptr = match env.get_direct_buffer_address(&direct_out) {
            Ok(p) if !p.is_null() => p,
            _ => return ERR_INVALID_ARG,
        };
        let cap = match env.get_direct_buffer_capacity(&direct_out) {
            Ok(c) => c,
            Err(_) => return ERR_INVALID_ARG,
        };
        let req = max_bytes as usize;
        if req > cap {
            return ERR_INVALID_ARG;
        }
        // SAFETY: `direct_out` is a valid direct ByteBuffer with capacity >= `req`.
        let out_slice = unsafe { std::slice::from_raw_parts_mut(ptr, req) };
        // SAFETY: `handle` must be a live pointer returned by `nativeOpenFd`; caller serializes access.
        let session = unsafe { &mut *(handle as *mut SymphoniaSession) };
        session.decode_into(out_slice)
    }));
    res.unwrap_or(ERR_PANIC)
}

#[no_mangle]
pub extern "system" fn Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeSeekFrame(
    _env: JNIEnv,
    _class: JClass,
    handle: jlong,
    target_frame: jlong,
) -> jlong {
    let res = catch_unwind(AssertUnwindSafe(|| -> jlong {
        if handle == 0 {
            return ERR_INVALID_HANDLE as jlong;
        }
        // SAFETY: `handle` must be a live pointer returned by `nativeOpenFd`; caller serializes access.
        let session = unsafe { &mut *(handle as *mut SymphoniaSession) };
        session.seek_frame(target_frame)
    }));
    res.unwrap_or(ERR_PANIC as jlong)
}

#[no_mangle]
pub extern "system" fn Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeClose(
    _env: JNIEnv,
    _class: JClass,
    handle: jlong,
) {
    let _ = catch_unwind(AssertUnwindSafe(|| {
        if handle != 0 {
            // SAFETY: `handle` was allocated via `Box::into_raw` in `nativeOpenFd` and is freed once.
            unsafe {
                drop(Box::from_raw(handle as *mut SymphoniaSession));
            }
        }
    }));
}

// ---------------------------------------------------------------------------
// Host unit tests (WAV / 24-bit PCM float / FLAC / corrupt / truncated / seek / 50x open-close)
// ---------------------------------------------------------------------------
#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Write;
    use std::path::PathBuf;
    use std::sync::atomic::{AtomicU64, Ordering};

    static TMP_COUNTER: AtomicU64 = AtomicU64::new(1);

    struct TempFile {
        path: PathBuf,
    }

    impl TempFile {
        fn new(ext: &str, bytes: &[u8]) -> Self {
            let id = TMP_COUNTER.fetch_add(1, Ordering::Relaxed);
            let path = std::env::temp_dir().join(format!(
                "zlaf_symphonia_test_{}_{}.{}",
                std::process::id(),
                id,
                ext
            ));
            let mut f = std::fs::File::create(&path).expect("create temp test file");
            f.write_all(bytes).expect("write temp test file");
            f.flush().expect("flush temp test file");
            Self { path }
        }

        fn open_source(&self, offset: u64, length: Option<u64>) -> Box<dyn MediaSource> {
            let f = std::fs::File::open(&self.path).expect("open temp test file");
            #[cfg(unix)]
            {
                use std::os::unix::io::AsRawFd;
                Box::new(Pread64MediaSource::from_dup_fd(f.as_raw_fd(), offset, length).unwrap())
            }
            #[cfg(not(unix))]
            {
                Box::new(Pread64MediaSource::from_file_range(f, offset, length).unwrap())
            }
        }
    }

    impl Drop for TempFile {
        fn drop(&mut self) {
            let _ = std::fs::remove_file(&self.path);
        }
    }

    /// Generates a deterministic 16-bit PCM WAV file.
    fn make_wav_i16(sample_rate: u32, channels: u16, frames: usize) -> Vec<u8> {
        let bits: u16 = 16;
        let block_align = channels * (bits / 8);
        let byte_rate = sample_rate * block_align as u32;
        let data_size = (frames * block_align as usize) as u32;
        let riff_size = 36u32 + data_size;

        let mut out = Vec::with_capacity((riff_size + 8) as usize);
        out.extend_from_slice(b"RIFF");
        out.extend_from_slice(&riff_size.to_le_bytes());
        out.extend_from_slice(b"WAVE");
        out.extend_from_slice(b"fmt ");
        out.extend_from_slice(&16u32.to_le_bytes());
        out.extend_from_slice(&1u16.to_le_bytes()); // PCM
        out.extend_from_slice(&channels.to_le_bytes());
        out.extend_from_slice(&sample_rate.to_le_bytes());
        out.extend_from_slice(&byte_rate.to_le_bytes());
        out.extend_from_slice(&block_align.to_le_bytes());
        out.extend_from_slice(&bits.to_le_bytes());
        out.extend_from_slice(b"data");
        out.extend_from_slice(&data_size.to_le_bytes());

        for f in 0..frames {
            for ch in 0..channels as usize {
                let sample = (((f * 13 + ch * 1000) % 20000) as i16).wrapping_sub(10000);
                out.extend_from_slice(&sample.to_le_bytes());
            }
        }
        out
    }

    /// Generates a deterministic 24-bit PCM WAV file.
    fn make_wav_i24(sample_rate: u32, channels: u16, frames: usize) -> Vec<u8> {
        let bits: u16 = 24;
        let block_align = channels * 3;
        let byte_rate = sample_rate * block_align as u32;
        let data_size = (frames * block_align as usize) as u32;
        let riff_size = 36u32 + data_size;

        let mut out = Vec::with_capacity((riff_size + 8) as usize);
        out.extend_from_slice(b"RIFF");
        out.extend_from_slice(&riff_size.to_le_bytes());
        out.extend_from_slice(b"WAVE");
        out.extend_from_slice(b"fmt ");
        out.extend_from_slice(&16u32.to_le_bytes());
        out.extend_from_slice(&1u16.to_le_bytes());
        out.extend_from_slice(&channels.to_le_bytes());
        out.extend_from_slice(&sample_rate.to_le_bytes());
        out.extend_from_slice(&byte_rate.to_le_bytes());
        out.extend_from_slice(&block_align.to_le_bytes());
        out.extend_from_slice(&bits.to_le_bytes());
        out.extend_from_slice(b"data");
        out.extend_from_slice(&data_size.to_le_bytes());

        for f in 0..frames {
            for ch in 0..channels as usize {
                let s: i32 = ((f as i32 * 257 + ch as i32 * 50000) % 4_000_000) - 2_000_000;
                let bytes = s.to_le_bytes();
                out.extend_from_slice(&bytes[0..3]);
            }
        }
        out
    }

    /// Generates a minimal valid FLAC file using a verbatim subframe (type 0x01).
    /// Encodes `frames` mono 16-bit samples at `sample_rate` with a proper CRC-8/CRC-16.
    fn crc8_flac(data: &[u8]) -> u8 {
        let mut crc: u8 = 0;
        for &b in data {
            crc ^= b;
            for _ in 0..8 {
                if (crc & 0x80) != 0 {
                    crc = (crc << 1) ^ 0x07;
                } else {
                    crc <<= 1;
                }
            }
        }
        crc
    }

    fn crc16_flac(data: &[u8]) -> u16 {
        let mut crc: u16 = 0;
        for &b in data {
            crc ^= (b as u16) << 8;
            for _ in 0..8 {
                if (crc & 0x8000) != 0 {
                    crc = (crc << 1) ^ 0x8005;
                } else {
                    crc <<= 1;
                }
            }
        }
        crc
    }

    fn make_minimal_flac_i16(sample_rate: u32, samples: &[i16]) -> Vec<u8> {
        let block_size = samples.len() as u16;
        let mut out = Vec::new();
        out.extend_from_slice(b"fLaC");
        // METADATA_BLOCK_HEADER: is_last=1, type=0 (STREAMINFO), length=34
        out.push(0x80);
        out.extend_from_slice(&[0x00, 0x00, 34]);
        // min/max block size
        out.extend_from_slice(&block_size.to_be_bytes());
        out.extend_from_slice(&block_size.to_be_bytes());
        // min/max frame size (0 = unknown)
        out.extend_from_slice(&[0, 0, 0, 0, 0, 0]);
        // sample_rate (20 bits) | channels-1 (3 bits) | bps-1 (5 bits) | total_samples (36 bits)
        let sr = sample_rate & 0xFFFFF;
        let ch_m1 = 0u64; // mono
        let bps_m1 = 15u64; // 16-bit
        let total = samples.len() as u64;
        let packed: u64 = ((sr as u64) << 44) | (ch_m1 << 41) | (bps_m1 << 36) | (total & 0xF_FFFF_FFFF);
        out.extend_from_slice(&packed.to_be_bytes());
        // MD5 signature (16 zero bytes = unset)
        out.extend_from_slice(&[0u8; 16]);

        // Frame header
        let frame_start = out.len();
        out.push(0xFF);
        out.push(0xF8); // sync + fixed blocking
        out.push(0x70 | 0x00); // block size=uncommon 16-bit at end, sample rate=get from streaminfo
        out.push(0x00 | 0x08 | 0x00); // mono (0x0), 16-bit (0x4 << 1 = 0x8), reserved 0
        out.push(0x00); // frame number 0 (UTF-8)
        out.extend_from_slice(&(block_size - 1).to_be_bytes()); // uncommon 16-bit block size - 1
        let header_crc = crc8_flac(&out[frame_start..]);
        out.push(header_crc);

        // Subframe header: 0 (pad) | 000001 (verbatim) | 0 (no wasted bits) = 0x02
        out.push(0x02);
        for &s in samples {
            out.extend_from_slice(&s.to_be_bytes());
        }
        let frame_crc = crc16_flac(&out[frame_start..]);
        out.extend_from_slice(&frame_crc.to_be_bytes());
        out
    }

    #[test]
    fn decodes_wav_i16_end_to_end() {
        let wav = make_wav_i16(48_000, 2, 4096);
        let tmp = TempFile::new("wav", &wav);
        let mut session = SymphoniaSession::open(tmp.open_source(0, None), Some("audio/wav"))
            .expect("open wav i16");

        let info = session.stream_info();
        assert_eq!(info.sample_rate, 48_000);
        assert_eq!(info.channels, 2);
        assert_eq!(info.bits_per_sample, 16);
        assert_eq!(info.total_frames, 4096);
        assert_eq!(info.encoding_type, ENCODING_PCM_16BIT);
        assert!(!session.codec_name().is_empty());

        let mut buf = vec![0u8; 512];
        let mut total_bytes = 0usize;
        loop {
            let n = session.decode_into(&mut buf);
            assert!(n >= 0, "unexpected decode error: {n}");
            if n == 0 {
                break;
            }
            total_bytes += n as usize;
        }
        assert_eq!(total_bytes, 4096 * 2 * 2);
    }

    #[test]
    fn decodes_wav_i24_as_pcm_float() {
        let wav = make_wav_i24(44_100, 2, 2048);
        let tmp = TempFile::new("wav", &wav);
        let mut session = SymphoniaSession::open(tmp.open_source(0, None), Some("audio/wav"))
            .expect("open wav i24");

        let info = session.stream_info();
        assert_eq!(info.sample_rate, 44_100);
        assert_eq!(info.channels, 2);
        assert_eq!(info.bits_per_sample, 24);
        assert_eq!(info.encoding_type, ENCODING_PCM_FLOAT);

        let mut buf = vec![0u8; 1024];
        let mut total_bytes = 0usize;
        loop {
            let n = session.decode_into(&mut buf);
            assert!(n >= 0, "unexpected decode error: {n}");
            if n == 0 {
                break;
            }
            total_bytes += n as usize;
        }
        assert_eq!(total_bytes, 2048 * 2 * 4);
    }

    #[test]
    fn decodes_flac_verbatim_end_to_end() {
        let samples: Vec<i16> = (0..1024).map(|i| ((i * 37) % 10000 - 5000) as i16).collect();
        let flac = make_minimal_flac_i16(44_100, &samples);
        let tmp = TempFile::new("flac", &flac);
        let mut session = SymphoniaSession::open(tmp.open_source(0, None), Some("audio/flac"))
            .expect("open flac");

        let info = session.stream_info();
        assert_eq!(info.sample_rate, 44_100);
        assert_eq!(info.channels, 1);
        assert_eq!(info.bits_per_sample, 16);
        assert_eq!(info.total_frames, 1024);
        assert_eq!(info.encoding_type, ENCODING_PCM_16BIT);
        assert_eq!(session.codec_name().to_ascii_lowercase(), "flac");

        let mut pcm = Vec::new();
        let mut chunk = vec![0u8; 300];
        loop {
            let n = session.decode_into(&mut chunk);
            assert!(n >= 0, "unexpected flac decode error: {n}");
            if n == 0 {
                break;
            }
            pcm.extend_from_slice(&chunk[..n as usize]);
        }
        assert_eq!(pcm.len(), samples.len() * 2);
        for (i, &expected) in samples.iter().enumerate() {
            let got = i16::from_le_bytes([pcm[i * 2], pcm[i * 2 + 1]]);
            assert_eq!(got, expected, "sample mismatch at frame {i}");
        }
    }

    #[test]
    fn seek_frame_positions_accurately_on_wav() {
        let wav = make_wav_i16(48_000, 2, 8192);
        let tmp = TempFile::new("wav", &wav);
        let mut session = SymphoniaSession::open(tmp.open_source(0, None), Some("audio/wav"))
            .expect("open wav");

        let pos = session.seek_frame(2048);
        assert_eq!(pos, 2048);

        let mut buf = vec![0u8; 4096];
        let mut remaining_bytes = 0usize;
        loop {
            let n = session.decode_into(&mut buf);
            assert!(n >= 0);
            if n == 0 {
                break;
            }
            remaining_bytes += n as usize;
        }
        assert_eq!(remaining_bytes, (8192 - 2048) * 2 * 2);

        // Negative seek rejected cleanly.
        assert_eq!(session.seek_frame(-10), ERR_INVALID_ARG as i64);
    }

    #[test]
    fn supports_bounded_offset_slice_inside_larger_file() {
        let prefix = vec![0xAAu8; 123];
        let wav = make_wav_i16(44_100, 1, 512);
        let suffix = vec![0x55u8; 77];
        let mut combined = Vec::new();
        combined.extend_from_slice(&prefix);
        combined.extend_from_slice(&wav);
        combined.extend_from_slice(&suffix);

        let tmp = TempFile::new("bin", &combined);
        let mut session = SymphoniaSession::open(
            tmp.open_source(prefix.len() as u64, Some(wav.len() as u64)),
            Some("audio/wav"),
        )
        .expect("open embedded wav slice");

        let mut buf = vec![0u8; 256];
        let mut total = 0usize;
        loop {
            let n = session.decode_into(&mut buf);
            assert!(n >= 0);
            if n == 0 {
                break;
            }
            total += n as usize;
        }
        assert_eq!(total, 512 * 2);
    }

    #[test]
    fn rejects_corrupt_and_empty_inputs_cleanly() {
        let garbage = vec![0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02, 0x03, 0x04];
        let tmp_bad = TempFile::new("bin", &garbage);
        assert!(SymphoniaSession::open(tmp_bad.open_source(0, None), None).is_err());

        let tmp_empty = TempFile::new("wav", &[]);
        assert!(SymphoniaSession::open(tmp_empty.open_source(0, None), Some("audio/wav")).is_err());
    }

    #[test]
    fn handles_truncated_wav_without_panicking() {
        let mut wav = make_wav_i16(48_000, 2, 4096);
        wav.truncate(1024);
        let tmp = TempFile::new("wav", &wav);
        let mut session = match SymphoniaSession::open(tmp.open_source(0, None), Some("audio/wav")) {
            Ok(s) => s,
            Err(_) => return, // Clean rejection on truncated input is also valid.
        };
        let mut buf = vec![0u8; 512];
        for _ in 0..100 {
            let n = session.decode_into(&mut buf);
            if n <= 0 {
                break;
            }
        }
    }

    #[test]
    fn fifty_open_close_cycles_succeed_without_leak_or_panic() {
        let wav = make_wav_i16(44_100, 2, 1024);
        let tmp = TempFile::new("wav", &wav);
        let mut buf = vec![0u8; 1024];
        for _ in 0..50 {
            let mut session = SymphoniaSession::open(tmp.open_source(0, None), Some("audio/wav"))
                .expect("open in loop");
            let n = session.decode_into(&mut buf);
            assert!(n > 0);
            drop(session);
        }
    }
}
