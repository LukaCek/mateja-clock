"""Source checks only; not task scheduling, SDK behavior or acoustic proof."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def test_backend_is_explicit_opt_in_and_does_not_construct_both_players():
    header = (ROOT / "include/AlarmAudio.h").read_text()
    assert '#if defined(MATEJA_TINY_PCM_WAV)' in header
    assert 'using AlarmWavBackend = tinywav::AlarmWavBackend;' in header
    assert 'using AlarmWavBackend = Audio;' in header
    assert 'AlarmWavBackend audio_' in header
    tiny = (ROOT / "experimental/tiny-wav/AlarmWavBackend.h").read_text()
    assert '#include <Audio.h>' not in tiny
    assert 'xTaskCreate' not in tiny
    ini = (ROOT / "platformio.ini").read_text()
    for env in ["cyd_quality_deploy", "cyd_photo_test"]:
        section = ini.split(f"[env:{env}]", 1)[1].split("[env:", 1)[0]
        assert "-DMATEJA_TINY_PCM_WAV" not in section


def test_wav_first_and_existing_delayed_fallback_are_preserved():
    header = (ROOT / "include/AlarmAudio.h").read_text()
    audio = (ROOT / "src/AlarmAudio.cpp").read_text()
    assert "kAlarmWavFallbackDelayMs = 10000" in header
    assert "now - wavDeadlineBaseMs_ >= kAlarmWavFallbackDelayMs" in audio
    assert 'playMelody("wav_timeout")' in audio
    assert "externalTakeoverPending_ = true" in audio
    assert "return tinywav::kStartupEstimate;" in audio


def test_tiny_keeps_square_gain_sd_cleanup_and_restart_admission():
    tiny = (ROOT / "experimental/tiny-wav/AlarmWavBackend.h").read_text()
    assert "player_.setGain(uint16_t(level_) * level_, 21U * 21U)" in tiny
    stop = tiny.split("void stopSong()", 1)[1].split("bool isRunning()", 1)[0]
    assert stop.index("player_.stop();") < stop.index("reader_.close();")
    connect = tiny.split("bool connecttoFS", 1)[1].split("void loop()", 1)[0]
    assert connect.index("startupMemoryAvailable()") < connect.index("reader_.open")
    assert connect.index("reader_.open") < connect.index("player_.start")
    audio = (ROOT / "src/AlarmAudio.cpp").read_text()
    assert "SdArbiter::take(kSdWaitMs)" in audio
    assert "SdArbiter::give()" in audio

def test_pdm_is_explicit_only_for_alarm_facade():
    core = (ROOT / "experimental/tiny-wav/TinyPcmWav.h").read_text()
    tiny = (ROOT / "experimental/tiny-wav/AlarmWavBackend.h").read_text()
    assert "Output output = Output::Stock" in core
    assert "Player::Output output = Player::Output::Pdm4" in tiny
    assert "pdmGainNumerator(ui_)" in tiny
    assert "sink_.acceptedFrames() / player_.outputFactor()" in tiny
