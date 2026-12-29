"""Reproducible host sequences through actual AlarmService + DeviceStore + TimeService update."""
import os
from pathlib import Path
import subprocess
ROOT = Path(__file__).resolve().parents[1]

def test_seeded_alarm_sequences(tmp_path):
    (tmp_path / "esp_timer.h").write_text("#pragma once\n#include <cstdint>\nextern int64_t monotonicUs;\ninline int64_t esp_timer_get_time(){return monotonicUs;}\n")
    source = (ROOT / "src/TimeService.cpp").read_text()
    constants = source[source.index("namespace {"):source.index("void TimeService::begin")]
    methods = source[source.index("bool TimeService::update()"):source.index("bool TimeService::wifiConnected()")]
    main = (ROOT / "src/main.cpp").read_text()
    serial_case = main[main.index("case alarmclock::AlarmSerialCommandType::Test:"):
                       main.index("case alarmclock::AlarmSerialCommandType::Snooze:")]
    unit = tmp_path / "seeded.cpp"
    unit.write_text('#include "seeded_alarm_fixture.cpp"\n#include "DiagnosticLog.h"\n' + constants + '\n#define time fakeTime\n' + methods + '\n#undef time\n' + '''
void TimeService::setFallbackEpochProvider(EpochProvider provider){fallbackProvider_=provider;}
void setNtpProof(bool value){ntpSynchronized.store(value);}
void syncNtp(time_t epoch){timeval v{};v.tv_sec=epoch;onNtpSync(&v);}
''' + '\nvoid serialTest(AlarmService& alarmService,TimeService& clockTime){switch(alarmclock::AlarmSerialCommandType::Test){' + serial_case + 'default:return;}}\n')
    exe = tmp_path / "seeded"
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-I", str(tmp_path), "-Itests", "-Itests/store", "-Iinclude", "-Isrc/rtclink",
                    str(unit), "src/DeviceStore.cpp", "src/AlarmService.cpp",
                    "src/AlarmLogic.cpp", "src/HomeLogic.cpp", "src/TimeSource.cpp",
                    "src/WifiConfig.cpp", "src/NtfyConfig.cpp", "src/ImmichConfig.cpp",
                    "src/AnniversaryLogic.cpp", "src/RtcLinkCore.cpp", "src/rtclink/RtclinkProtocol.cpp", "src/AlarmSwitchGuard.cpp", "-o", str(exe)], check=True, cwd=ROOT)
    subprocess.run([exe, os.environ.get("ALARM_SEED_START", "0"),
                    os.environ.get("ALARM_SEED_COUNT", "300"),
                    os.environ.get("ALARM_SEED_STEPS", "1000")], check=True)
