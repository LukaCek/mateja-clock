#!/usr/bin/env python3
"""Compile exact SetupPortal local renderer bodies without ESP Wi-Fi backend."""
import pathlib, sys
source = pathlib.Path(sys.argv[1]).read_text()
def section(start,end):
    return source[source.index(start):source.index(end,source.index(start))]
# Only pure renderer code; helpers/entry points are copied exactly at build
# time, not reimplemented. The class declaration is the production header.
render = section('void SetupPortal::menu(', 'bool SetupPortal::request(')
helpers = section('void label(', '// The SDK callback')
prefix = '#include "SetupPortal.h"\n#include "ClockUi.h"\n#include <cstdio>\nnamespace {\nconstexpr uint16_t bg=0x1082, warm=0xFF7B, coral=0xEBAC;\n'
pathlib.Path(sys.argv[2]).write_text(prefix+helpers+'\n}\n'+render)
