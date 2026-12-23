#!/bin/bash
# PostToolUse (Edit|Write): a ported Python file changed -> remind Claude that
# cpp_port/ needs the same change (mapping: cpp_port/README.md, "B -> W").
input=$(cat)
path=$(printf '%s' "$input" | sed -n 's/.*"file_path"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)
path=$(printf '%s' "$path" | sed 's|\\\\|/|g; s|\\|/|g')

case "$path" in
    */Code/nebulae/*.py) ;;
    */Code/nebio/include/nebio.h) cpp="cpp_port/src/nebio_api.h and cpp_port/src/real_backends.cpp" ;;
    *) exit 0 ;;
esac

if [ -z "$cpp" ]; then
    name=$(basename "$path" .py)
    case "$name" in
        switch|shiftregister) cpp="cpp_port/src/inputs.*" ;;
        leddriver) cpp="cpp_port/src/nebio.* (LedDriver)" ;;
        calibration_collector|check_calibration) cpp="cpp_port/src/calibration.*" ;;
        bootleds) cpp="cpp_port/src/main_bootleds.cpp" ;;
        nebulae) cpp="cpp_port/src/nebulae.* (and pihost.* for the Pi-only parts)" ;;
        control|digitaldata|nebio|encoderpages|settings|wavewriter|nebmixer|configsettings|classlogger|nconfig|nebconfig|textfile|fatal|conductor|filehandler|controlhandler|controlhandlerEncoders|controlhandlerSC|controlhandlerProg|controlhandlerPD|ui|scripts|encoder|fileloader|kernelswitch|pdconvert|logger|loopprofile|endtimer)
            cpp="cpp_port/src/$name.*" ;;
        *) exit 0 ;;
    esac
fi

msg="C++ PORT: $(basename "$path") is ported to $cpp. Make the same change there (faithful port), update the scenarios in cpp_port/tests/scenarios/ that call what changed, and run cpp_port/run_tests.sh in WSL (Python: /home/niksan/cpp_port_venv/bin/python3). Regenerate tests/expected/ only when Python and C++ agree."
printf '{"hookSpecificOutput":{"hookEventName":"PostToolUse","additionalContext":"%s"}}\n' "$msg"
