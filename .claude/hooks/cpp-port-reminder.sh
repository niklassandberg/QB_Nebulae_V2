#!/bin/bash
# PostToolUse (Edit|Write): a Python file the web pages (NebFile) still use
# changed, or nebio's C API -> remind Claude that the C++ Nebulae needs the
# same change (mapping: cpp_port/README.md, "B -> W").
input=$(cat)
path=$(printf '%s' "$input" | sed -n 's/.*"file_path"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)
path=$(printf '%s' "$path" | sed 's|\\\\|/|g; s|\\|/|g')

case "$path" in
    */Code/nebulae/*.py) cpp="cpp_port/src/$(basename "$path" .py).*" ;;
    */Code/nebio/include/nebio.h)
        cpp="cpp_port/src/nebio_api.h, cpp_port/src/real_backends.cpp and Code/nebio/tools/nebio.py" ;;
    *) exit 0 ;;
esac

msg="C++ PORT: $(basename "$path") has its C++ side in $cpp, which Nebulae runs (the Python copy is only for the web pages). Make the same change there, update the scenarios in cpp_port/tests/scenarios/ that call what changed, and run cpp_port/run_tests.sh in WSL. A changed trace goes to tests/expected/ only after checking the difference by hand."
printf '{"hookSpecificOutput":{"hookEventName":"PostToolUse","additionalContext":"%s"}}\n' "$msg"
