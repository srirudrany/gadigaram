#include "audio_engine.h"
#include <FS.h>
#include <SD_MMC.h>
#include <Wire.h>
#include "ESP_I2S.h"
#include "es8311.h"
#include "hw_manager.h"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#include "minimp3.h"

#define AUDIO_I2S_BCLK  41
#define AUDIO_I2S_LRCK  45
#define AUDIO_I2S_DOUT  40
#define AUDIO_I2S_DIN   42
#define AUDIO_I2S_MCLK  16
#define AUDIO_PA_PIN    46

#define AUDIO_DEFAULT_RATE 16000

static I2SClass s_i2s;
static es8311_handle_t s_es8311 = nullptr;
static bool s_codec_ok = false;

static AudioTrackInfo s_tracks[AUDIO_MAX_TRACKS];
static int s_track_count = 0;
static int s_current_idx = 0;

static volatile bool s_playing = false;
static volatile bool s_shuffle = false;
static volatile bool s_repeat = false;
static volatile int s_volume = 72;
static volatile uint32_t s_elapsed_sec = 0;
static volatile uint32_t s_total_sec = 180;
static volatile uint8_t s_rms_level = 0;
static volatile bool s_request_reload = false;
static volatile int s_seek_request_pct = -1;

static uint32_t s_current_rate = AUDIO_DEFAULT_RATE;
static TaskHandle_t s_audio_task = nullptr;

static void set_pa_enabled(bool en) {
  pinMode(AUDIO_PA_PIN, OUTPUT);
  digitalWrite(AUDIO_PA_PIN, en ? HIGH : LOW);
}

static bool configure_i2s_and_codec(uint32_t sample_rate) {
  if (sample_rate < 8000 || sample_rate > 48000) sample_rate = AUDIO_DEFAULT_RATE;
  if (s_codec_ok && sample_rate == s_current_rate) return true;

  s_i2s.end();
  s_i2s.setPins(AUDIO_I2S_BCLK, AUDIO_I2S_LRCK, AUDIO_I2S_DOUT, AUDIO_I2S_DIN, AUDIO_I2S_MCLK);
  if (!s_i2s.begin(I2S_MODE_STD, sample_rate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) {
    return false;
  }

  if (!s_es8311) {
    s_es8311 = es8311_create(0, ES8311_ADDRRES_0);
  }
  if (!s_es8311) return false;

  const es8311_clock_config_t clk = {
    .mclk_inverted = false,
    .sclk_inverted = false,
    .mclk_from_mclk_pin = true,
    .mclk_frequency = (int)(sample_rate * 256),
    .sample_frequency = (int)sample_rate
  };

  if (es8311_init(s_es8311, &clk, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16) != ESP_OK) {
    return false;
  }
  es8311_sample_frequency_config(s_es8311, clk.mclk_frequency, clk.sample_frequency);
  es8311_microphone_config(s_es8311, false);
  es8311_voice_volume_set(s_es8311, s_volume, NULL);
  es8311_microphone_gain_set(s_es8311, (es8311_mic_gain_t)3);

  s_current_rate = sample_rate;
  s_codec_ok = true;
  return true;
}

static void clean_title_from_filename(const char *fname, char *out, size_t out_len) {
  const char *slash = strrchr(fname, '/');
  const char *base = slash ? slash + 1 : fname;
  strncpy(out, base, out_len - 1);
  out[out_len - 1] = '\0';
  char *dot = strrchr(out, '.');
  if (dot) *dot = '\0';
  for (size_t i = 0; out[i]; i++) {
    if (out[i] == '_' || out[i] == '-') out[i] = ' ';
    if (out[i] >= 'a' && out[i] <= 'z') out[i] -= 32;
  }
}

static void scan_dir(const char *dirpath) {
  File root = SD_MMC.open(dirpath);
  if (!root || !root.isDirectory()) return;

  File f = root.openNextFile();
  while (f && s_track_count < AUDIO_MAX_TRACKS) {
    if (!f.isDirectory()) {
      String name = String(f.name());
      String lower = name;
      lower.toLowerCase();
      bool is_mp3 = lower.endsWith(".mp3");
      bool is_wav = lower.endsWith(".wav");
      if ((is_mp3 || is_wav) && !name.startsWith(".")) {
        AudioTrackInfo &t = s_tracks[s_track_count++];
        memset(&t, 0, sizeof(t));
        String full = String(dirpath);
        if (!full.endsWith("/")) full += "/";
        // Handle whether f.name() includes leading path
        if (name.startsWith("/")) full = name;
        else full += name;
        strncpy(t.path, full.c_str(), sizeof(t.path) - 1);
        clean_title_from_filename(t.path, t.title, sizeof(t.title));
        snprintf(t.subtitle, sizeof(t.subtitle), "TF CARD · %s", is_mp3 ? "MP3" : "WAV");
        t.is_mp3 = is_mp3;
        t.is_demo = false;
        t.size_bytes = f.size();
      }
    }
    f = root.openNextFile();
  }
  root.close();
}

static void add_demo_track() {
  AudioTrackInfo &t = s_tracks[s_track_count++];
  memset(&t, 0, sizeof(t));
  strcpy(t.path, "");
  strcpy(t.title, "A WALK // SYNTH");
  strcpy(t.subtitle, "GADIGARAM · BUILT-IN DEMO");
  t.is_mp3 = false;
  t.is_demo = true;
  t.size_bytes = 0;
}

static uint8_t compute_rms_16(const int16_t *samples, size_t count) {
  if (count == 0) return 0;
  uint64_t sum = 0;
  size_t step = (count > 256) ? (count / 128) : 1;
  size_t n = 0;
  for (size_t i = 0; i < count; i += step) {
    int32_t v = samples[i];
    sum += (uint64_t)(v * v);
    n++;
  }
  float rms = sqrtf((float)sum / (float)(n ? n : 1));
  int pct = (int)(rms / 160.0f);
  return (uint8_t)constrain(pct, 0, 100);
}

static void play_demo_synth_loop() {
  configure_i2s_and_codec(16000);
  set_pa_enabled(true);
  s_total_sec = 180;

  static int16_t buf[512]; // 256 stereo frames
  // Warm pentatonic chord progression frequencies
  const float notes[] = { 220.0f, 261.63f, 329.63f, 392.0f, 440.0f, 329.63f, 293.66f, 261.63f };
  float phase1 = 0.0f, phase2 = 0.0f;
  uint32_t start_ms = millis();

  while (s_playing && !s_request_reload) {
    uint32_t elapsed = (millis() - start_ms) / 1000;
    s_elapsed_sec = elapsed % s_total_sec;
    int note_idx = (elapsed / 2) % 8;
    float f1 = notes[note_idx];
    float f2 = f1 * 0.5f;

    for (int i = 0; i < 256; i++) {
      phase1 += 2.0f * 3.1415926f * f1 / 16000.0f;
      phase2 += 2.0f * 3.1415926f * f2 / 16000.0f;
      if (phase1 > 6.283185f) phase1 -= 6.283185f;
      if (phase2 > 6.283185f) phase2 -= 6.283185f;
      float s = (sinf(phase1) * 0.45f + sinf(phase2) * 0.35f) * 7500.0f;
      int16_t v = (int16_t)s;
      buf[i * 2] = v;
      buf[i * 2 + 1] = v;
    }
    s_rms_level = compute_rms_16(buf, 512);
    s_i2s.write((const uint8_t *)buf, sizeof(buf));
  }
  s_rms_level = 0;
}

static void play_wav_file(const AudioTrackInfo &track) {
  File f = SD_MMC.open(track.path, FILE_READ);
  if (!f) {
    s_playing = false;
    return;
  }

  uint8_t hdr[44];
  if (f.read(hdr, 44) != 44) {
    f.close();
    s_playing = false;
    return;
  }
  uint16_t channels = hdr[22] | (hdr[23] << 8);
  uint32_t sample_rate = hdr[24] | (hdr[25] << 8) | (hdr[26] << 16) | (hdr[27] << 24);
  uint32_t byte_rate = hdr[28] | (hdr[29] << 8) | (hdr[30] << 16) | (hdr[31] << 24);
  if (channels == 0 || channels > 2) channels = 2;
  if (sample_rate < 8000 || sample_rate > 48000) sample_rate = 16000;
  if (byte_rate == 0) byte_rate = sample_rate * channels * 2;

  uint32_t data_bytes = (track.size_bytes > 44) ? (track.size_bytes - 44) : 1;
  s_total_sec = max((uint32_t)1, data_bytes / byte_rate);

  configure_i2s_and_codec(sample_rate);
  set_pa_enabled(true);

  static int16_t in_buf[512];
  static int16_t out_buf[1024];

  while (s_playing && !s_request_reload && f.available()) {
    if (s_seek_request_pct >= 0) {
      int pct = s_seek_request_pct;
      s_seek_request_pct = -1;
      uint32_t target = 44 + (uint32_t)(((uint64_t)data_bytes * pct) / 100ULL);
      target &= ~3U;
      f.seek(target);
    }

    size_t n = f.read((uint8_t *)in_buf, sizeof(in_buf));
    if (n == 0) break;

    uint32_t pos = (f.position() > 44) ? (f.position() - 44) : 0;
    s_elapsed_sec = pos / byte_rate;

    if (channels == 1) {
      size_t samples = n / 2;
      for (size_t i = 0; i < samples; i++) {
        out_buf[i * 2] = in_buf[i];
        out_buf[i * 2 + 1] = in_buf[i];
      }
      s_rms_level = compute_rms_16(out_buf, samples * 2);
      s_i2s.write((const uint8_t *)out_buf, samples * 4);
    } else {
      s_rms_level = compute_rms_16(in_buf, n / 2);
      s_i2s.write((const uint8_t *)in_buf, n);
    }
  }

  f.close();
  s_rms_level = 0;
}

static void play_mp3_file(const AudioTrackInfo &track) {
  File f = SD_MMC.open(track.path, FILE_READ);
  if (!f) {
    s_playing = false;
    return;
  }

  static mp3dec_t mp3d;
  mp3dec_init(&mp3d);

  const size_t INBUF_SZ = 8192;
  uint8_t *inbuf = (uint8_t *)heap_caps_malloc(INBUF_SZ, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  int16_t *pcm = (int16_t *)heap_caps_malloc(MINIMP3_MAX_SAMPLES_PER_FRAME * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  int16_t *stereo = (int16_t *)heap_caps_malloc(MINIMP3_MAX_SAMPLES_PER_FRAME * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

  if (!inbuf || !pcm || !stereo) {
    if (inbuf) free(inbuf);
    if (pcm) free(pcm);
    if (stereo) free(stereo);
    f.close();
    s_playing = false;
    return;
  }

  // Estimate duration assuming ~128 kbps until first frame reveals bitrate
  s_total_sec = max((uint32_t)1, track.size_bytes / 16000U);
  size_t buffered = 0;
  bool codec_set = false;
  uint32_t bytes_per_sec = 16000;

  while (s_playing && !s_request_reload) {
    if (s_seek_request_pct >= 0) {
      int pct = s_seek_request_pct;
      s_seek_request_pct = -1;
      uint32_t target = (uint32_t)(((uint64_t)track.size_bytes * pct) / 100ULL);
      f.seek(target);
      buffered = 0;
    }

    if (buffered < INBUF_SZ / 2 && f.available()) {
      size_t got = f.read(inbuf + buffered, INBUF_SZ - buffered);
      buffered += got;
    }
    if (buffered == 0) break;

    mp3dec_frame_info_t info;
    int samples = mp3dec_decode_frame(&mp3d, inbuf, (int)buffered, pcm, &info);

    if (info.frame_bytes > 0) {
      buffered -= info.frame_bytes;
      if (buffered > 0) {
        memmove(inbuf, inbuf + info.frame_bytes, buffered);
      }
    } else {
      break;
    }

    if (samples > 0) {
      if (!codec_set) {
        configure_i2s_and_codec(info.hz);
        set_pa_enabled(true);
        if (info.bitrate_kbps > 0) {
          bytes_per_sec = (info.bitrate_kbps * 1000) / 8;
          s_total_sec = max((uint32_t)1, track.size_bytes / bytes_per_sec);
        }
        codec_set = true;
      }
      s_elapsed_sec = f.position() / (bytes_per_sec ? bytes_per_sec : 16000);

      if (info.channels == 1) {
        for (int i = 0; i < samples; i++) {
          stereo[i * 2] = pcm[i];
          stereo[i * 2 + 1] = pcm[i];
        }
        s_rms_level = compute_rms_16(stereo, samples * 2);
        s_i2s.write((const uint8_t *)stereo, samples * 4);
      } else {
        s_rms_level = compute_rms_16(pcm, samples * 2);
        s_i2s.write((const uint8_t *)pcm, samples * 4);
      }
    }
  }

  free(inbuf);
  free(pcm);
  free(stereo);
  f.close();
  s_rms_level = 0;
}

static void audio_task_fn(void *param) {
  LV_UNUSED(param);
  for (;;) {
    if (!s_playing || s_track_count == 0) {
      s_rms_level = 0;
      vTaskDelay(pdMS_TO_TICKS(40));
      continue;
    }

    s_request_reload = false;
    s_elapsed_sec = 0;
    const AudioTrackInfo &track = s_tracks[s_current_idx];

    if (track.is_demo) {
      play_demo_synth_loop();
    } else if (track.is_mp3) {
      play_mp3_file(track);
    } else {
      play_wav_file(track);
    }

    if (s_playing && !s_request_reload) {
      // Track finished naturally -> advance
      if (s_repeat) {
        // replay same track
      } else if (s_shuffle && s_track_count > 1) {
        s_current_idx = random(0, s_track_count);
      } else {
        s_current_idx = (s_current_idx + 1) % s_track_count;
      }
    }
  }
}

bool audio_init() {
  set_pa_enabled(false);
  configure_i2s_and_codec(AUDIO_DEFAULT_RATE);

  s_track_count = 0;
  if (hw_sd_mounted()) {
    scan_dir("/");
    scan_dir("/music");
    scan_dir("/Music");
    scan_dir("/AUDIO");
  }
  if (s_track_count == 0) {
    add_demo_track();
  }

  xTaskCreatePinnedToCore(audio_task_fn, "gad_audio", 12288, NULL, 2, &s_audio_task, 0);
  return true;
}

void audio_play_index(int idx) {
  if (s_track_count == 0) return;
  s_current_idx = ((idx % s_track_count) + s_track_count) % s_track_count;
  s_playing = true;
  s_request_reload = true;
}

void audio_toggle_play() {
  if (s_playing) {
    s_playing = false;
    set_pa_enabled(false);
  } else {
    s_playing = true;
    s_request_reload = true;
  }
}

void audio_stop() {
  s_playing = false;
  s_request_reload = true;
  set_pa_enabled(false);
}

void audio_next() {
  if (s_track_count == 0) return;
  if (s_shuffle && s_track_count > 1) {
    s_current_idx = random(0, s_track_count);
  } else {
    s_current_idx = (s_current_idx + 1) % s_track_count;
  }
  s_request_reload = true;
}

void audio_prev() {
  if (s_track_count == 0) return;
  s_current_idx = (s_current_idx - 1 + s_track_count) % s_track_count;
  s_request_reload = true;
}

void audio_toggle_shuffle() { s_shuffle = !s_shuffle; }
void audio_toggle_repeat() { s_repeat = !s_repeat; }

void audio_set_volume(int vol_0_100) {
  s_volume = constrain(vol_0_100, 0, 100);
  if (s_es8311) {
    es8311_voice_volume_set(s_es8311, s_volume, NULL);
  }
}

int audio_get_volume() { return s_volume; }

void audio_seek_percent(int pct_0_100) {
  s_seek_request_pct = constrain(pct_0_100, 0, 100);
}

int audio_track_count() { return s_track_count; }
int audio_current_index() { return s_current_idx; }
const AudioTrackInfo *audio_current_track() {
  return (s_track_count > 0) ? &s_tracks[s_current_idx] : nullptr;
}
bool audio_is_playing() { return s_playing; }
bool audio_is_shuffle() { return s_shuffle; }
bool audio_is_repeat() { return s_repeat; }
uint32_t audio_elapsed_sec() { return s_elapsed_sec; }
uint32_t audio_total_sec() { return s_total_sec; }
uint8_t audio_get_rms_level() { return s_rms_level; }

void audio_on_sleep() {
  s_playing = false;
  s_request_reload = true;
  set_pa_enabled(false);
}

uint8_t audio_sample_mic_rms() {
  if (!s_codec_ok || s_playing) return 0;
  static int16_t mic_buf[256];
  size_t n = s_i2s.readBytes((char *)mic_buf, sizeof(mic_buf));
  if (n < 16) return 0;
  return compute_rms_16(mic_buf, n / 2);
}

void audio_play_ui_chime(uint16_t freq_hz, uint16_t duration_ms) {
  if (s_playing || !s_codec_ok) return;
  set_pa_enabled(true);
  int frames = (s_current_rate * duration_ms) / 1000;
  static int16_t chunk[256];
  float phase = 0.0f;
  float step = 2.0f * 3.1415926f * freq_hz / (float)s_current_rate;
  int sent = 0;
  while (sent < frames) {
    int n = min(128, frames - sent);
    for (int i = 0; i < n; i++) {
      float env = 1.0f - (float)(sent + i) / (float)frames;
      int16_t v = (int16_t)(sinf(phase) * env * 6000.0f);
      phase += step;
      chunk[i * 2] = v;
      chunk[i * 2 + 1] = v;
    }
    s_i2s.write((const uint8_t *)chunk, n * 4);
    sent += n;
  }
  set_pa_enabled(false);
}
