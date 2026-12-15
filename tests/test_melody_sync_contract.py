from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def test_melody_ota_reuses_guard_and_verifies_before_publication():
    ota=(ROOT/"src/OtaService.cpp").read_text()
    portal=(ROOT/"src/PortalServices.cpp").read_text()
    upload=(ROOT/"src/MelodyUpload.cpp").read_text()
    assert "portalota::Action::Melodies" in portal
    assert "requestMelodySync()" in ota
    assert 'releases/download/v%s/%s' in ota
    pump=ota.split("void OtaService::pumpMelodyDownload",1)[1].split("void OtaService::finishMelodyDownload",1)[0]
    assert pump.index("c.alarmActive") < pump.index("stream_->read")
    finish=ota.split("void OtaService::finishMelodyDownload",1)[1].split("bool OtaService::beginFirmwareDownload",1)[0]
    assert finish.index("strcmp(hex,e.sha)") < finish.index("m.upload.finish()")
    publish=upload.split("bool MelodyUpload::finish()",1)[1]
    assert publish.index("validPath") < publish.index("SD.rename")
    assert "SD.exists(alarmmelody::path(slot))" in publish
    assert "SD.remove(alarmmelody::path" not in upload

def test_automatic_assets_only_after_validated_ota():
    ota=(ROOT/'src/OtaService.cpp').read_text()
    health=ota.split('void OtaService::updateFirstBootHealth()',1)[1].split('void OtaService::update(',1)[0]
    assert health.index('esp_ota_mark_app_valid_cancel_rollback() == ESP_OK') < health.index('melodySyncAfterOta_=configured_ && sdMounted_')
    tick=ota.split('void OtaService::tickPortalRequest',1)[1].split('bool OtaService::requestCheck',1)[0]
    assert 'c.rebootSafe' in tick and 'stationRestored' in tick
    assert tick.index('melodySyncAfterOta_=false') < tick.index('requestMelodySync()')
