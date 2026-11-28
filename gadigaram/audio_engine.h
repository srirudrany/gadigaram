#pragma once

#include <Arduino.h>

#define AUDIO_MAX_TRACKS 96

struct AudioTrackInfo {
  char path[128];
  char title[48];
  char subtitle[32];
  bool is_mp3;
  bool is_demo;
  uint32_t size_bytes;
};

// Initialize I2S, ES8311 codec, NS4150B amplifier, and scan SD card for audio files
bool audio_init();

// Playback controls (thread-safe, called from UI)
void audio_play_index(int idx);
void audio_toggle_play();
void audio_stop();
void audio_next();
void audio_prev();
void audio_toggle_shuffle();
void audio_toggle_repeat();
void audio_set_volume(int vol_0_100);
int audio_get_volume();
void audio_seek_percent(int pct_0_100);

// Status queries
int audio_track_count();
int audio_current_index();
const AudioTrackInfo *audio_current_track();
bool audio_is_playing();
bool audio_is_shuffle();
bool audio_is_repeat();
uint32_t audio_elapsed_sec();
uint32_t audio_total_sec();
uint8_t audio_get_rms_level(); // 0..100 for live level meter / face mouth

// Sleep power hook (turns off NS4150B amp cleanly)
void audio_on_sleep();

// Microphone helpers for Gemini Live
uint8_t audio_sample_mic_rms();
void audio_play_ui_chime(uint16_t freq_hz, uint16_t duration_ms);
