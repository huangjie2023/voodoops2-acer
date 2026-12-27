#!/usr/bin/env python3
"""Minimal merge of VoodooPS2Keyboard into VoodooPS2Controller on official 2.3.8 source.
Keeps all official Controller source/files intact (findMouseDevice, ApplePS2MouseDevice,
addMatchingNotification, OEM profiles). Only adds Keyboard.cpp to the Controller target
plus the corresponding personality and IOHIDFamily dependency.
"""
import os
import re
import plistlib
import sys

ROOT = os.getcwd()
PBX = os.path.join(ROOT, "VoodooPS2Controller.xcodeproj/project.pbxproj")
CTRL_PLIST = os.path.join(ROOT, "VoodooPS2Controller/VoodooPS2Controller-Info.plist")
KBD_PLIST = os.path.join(ROOT, "VoodooPS2Keyboard/VoodooPS2Keyboard-Info.plist")
KBD_CPP = os.path.join(ROOT, "VoodooPS2Keyboard/VoodooPS2Keyboard.cpp")

KBD_CPP_REF = "84167836161B5613002C60E6 /* VoodooPS2Keyboard.cpp in Sources */"
KBD_H_REF = "84833FC2161B69C700845294 /* VoodooPS2Keyboard.h in Headers */"
ADB_H_REF = "84833FAA161B629500845294 /* ApplePS2ToADBMap.h in Headers */"
CTRL_SOURCES = "8416780D161B55B2002C60E6"
CTRL_HEADERS = "8416780F161B55B2002C60E6"
CTRL_DEBUG = "84167825161B55B2002C60E6"
CTRL_RELEASE = "84167826161B55B2002C60E6"

def read(p):
    with open(p, "r", encoding="utf-8", errors="surrogateescape") as f:
        return f.read()

def write(p, s):
    with open(p, "w", encoding="utf-8", errors="surrogateescape") as f:
        f.write(s)

def patch_pbx():
    s = read(PBX)
    # 1. Add Keyboard.cpp to Controller Sources phase
    pat = re.compile(r"(" + CTRL_SOURCES + r" /\* Sources \*/ = \{.*?files = \(\n)(.*?)(\n\t\t\t\);)", re.S)
    m = pat.search(s)
    assert m, "Controller Sources phase not found"
    assert KBD_CPP_REF not in m.group(2), "Keyboard.cpp already in Controller Sources"
    s = s[:m.start(2)] + m.group(2) + "\n\t\t\t\t" + KBD_CPP_REF + "," + s[m.end(2):]

    # 2. Add Keyboard.h and ApplePS2ToADBMap.h to Controller Headers phase
    pat = re.compile(r"(" + CTRL_HEADERS + r" /\* Headers \*/ = \{.*?files = \(\n)(.*?)(\n\t\t\t\);)", re.S)
    m = pat.search(s)
    assert m, "Controller Headers phase not found"
    assert KBD_H_REF not in m.group(2), "Keyboard.h already in Controller Headers"
    s = s[:m.start(2)] + m.group(2) + "\n\t\t\t\t" + ADB_H_REF + "," + "\n\t\t\t\t" + KBD_H_REF + "," + s[m.end(2):]

    # 3. Add HEADER_SEARCH_PATHS to Controller Debug/Release configs
    for cfg in (CTRL_DEBUG, CTRL_RELEASE):
        pat = re.compile(r"(" + cfg + r" /\* (?:Debug|Release) \*/ = \{.*?buildSettings = \{\n)(.*?)(\n\t\t\t\};)", re.S)
        m = pat.search(s)
        assert m, f"Controller config {cfg} not found"
        assert "HEADER_SEARCH_PATHS" not in m.group(2), "HEADER_SEARCH_PATHS already set"
        addition = (
            '\n\t\t\t\tHEADER_SEARCH_PATHS = (\n'
            '\t\t\t\t\t"$(inherited)",\n'
            '\t\t\t\t\t"$(PROJECT_DIR)/VoodooPS2Controller",\n'
            '\t\t\t\t);'
        )
        s = s[:m.start(2)] + m.group(2) + addition + s[m.end(2):]

    write(PBX, s)
    print("pbxproj patched")

def patch_plist():
    cs = read(CTRL_PLIST)
    ks = read(KBD_PLIST)
    ctrl = plistlib.loads(cs.encode("utf-8"))
    kbd = plistlib.loads(ks.encode("utf-8"))
    assert "ApplePS2Keyboard" not in ctrl["IOKitPersonalities"]
    kbd_personality = kbd["IOKitPersonalities"]["ApplePS2Keyboard"]
    kbd_personality["CFBundleIdentifier"] = "as.acidanthera.voodoo.driver.PS2Controller"
    ctrl["IOKitPersonalities"]["ApplePS2Keyboard"] = kbd_personality
    ctrl["OSBundleLibraries"]["com.apple.iokit.IOHIDFamily"] = "1.0.0b1"

    # Textual insertion to preserve Apple's original plist formatting
    # Extract the ApplePS2Keyboard dict block from original Keyboard-Info.plist
    start = ks.find("\t\t<key>ApplePS2Keyboard</key>")
    assert start >= 0
    end = ks.find("\n\t\t</dict>\n", start)
    assert end >= 0
    block = ks[start:end + len("\n\t\t</dict>")]
    assert "as.acidanthera.voodoo.driver.PS2Keyboard" in block
    block = block.replace("as.acidanthera.voodoo.driver.PS2Keyboard", "as.acidanthera.voodoo.driver.PS2Controller")
    # Insert right before the closing of IOKitPersonalities dict (before OSBundleCompatibleVersion)
    marker = "\t</dict>\n\t<key>OSBundleCompatibleVersion</key>"
    assert cs.count(marker) == 1, "IOKitPersonalities close marker not unique"
    cs = cs.replace(marker, block + "\n" + marker, 1)
    # Add IOHIDFamily to OSBundleLibraries
    lib_marker = '\t\t<key>com.apple.iokit.IOACPIFamily</key>\n\t\t<string>1.0.0d1</string>\n'
    assert cs.count(lib_marker) == 1, "OSBundleLibraries marker not unique"
    cs = cs.replace(lib_marker, lib_marker + '\t\t<key>com.apple.iokit.IOHIDFamily</key>\n\t\t<string>1.0.0b1</string>\n', 1)
    # Verify semantic equality
    result = plistlib.loads(cs.encode("utf-8"))
    assert result["IOKitPersonalities"]["ApplePS2Keyboard"] == kbd_personality
    assert result["OSBundleLibraries"]["com.apple.iokit.IOHIDFamily"] == "1.0.0b1"
    write(CTRL_PLIST, cs)
    print("Info.plist patched")

def patch_cpp():
    s = read(KBD_CPP)
    marker = '#include "ApplePS2ToADBMap.h"\n'
    assert s.count(marker) >= 1
    addition = (
        "\n#ifdef DEBUG\n"
        '#ifndef kMergedConfiguration\n'
        '#define kMergedConfiguration "Merged Configuration"\n'
        "#endif\n"
        "#endif\n"
    )
    s = s.replace(marker, addition + marker, 1)
    write(KBD_CPP, s)
    print("VoodooPS2Keyboard.cpp patched")

if __name__ == "__main__":
    patch_pbx()
    patch_plist()
    patch_cpp()
    print("merge patch complete")
