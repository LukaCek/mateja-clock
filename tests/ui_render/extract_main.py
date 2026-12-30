#!/usr/bin/env python3
"""Extract exact renderer bodies, without executing main's hardware/worker logic."""
import pathlib,sys
source=pathlib.Path(sys.argv[1]).read_text()
def section(start,end):
    a=source.index(start);return source[a:source.index(end,a)]
pathlib.Path(sys.argv[2]).write_text(
    section('void drawAnniversaryInvitationView(','void startOtaTransferScreen(')+
    section('void drawAnniversaryPreviewInvitation(){','bool realAnniversaryTakesPriority(){')+
    section('void drawVolumeOverlay() {','// Reacts to the physical controls'))
