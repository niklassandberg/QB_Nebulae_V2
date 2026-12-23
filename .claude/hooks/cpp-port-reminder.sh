#!/bin/bash
# PostToolUse (Edit|Write): a Python file the web pages (NebFile) share with
# Nebulae changed, or nebio's C API -> remind Claude that the C++ Nebulae needs
# the same change (mapping: Code/nebulae/README.md, "B -> W").
input=$(cat)
path=$(printf '%s' "$input" | sed -n 's/.*"file_path"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)
path=$(printf '%s' "$path" | sed 's|\\\\|/|g; s|\\|/|g')

case "$path" in
    */Code/web/NebFile/NebFile.py|*/Code/web/NebFile/file_operations.py) exit 0 ;;
    */Code/web/NebFile/*.py) cpp="Code/nebulae/src/$(basename "$path" .py).*" ;;
    */Code/nebio/include/nebio.h)
        cpp="Code/nebulae/src/nebio_api.h, Code/nebulae/src/real_backends.cpp and Code/nebio/tools/nebio.py" ;;
    *) exit 0 ;;
esac

msg="C++ PORT: $(basename "$path") has its C++ side in $cpp, which Nebulae runs (the Python copy is only for the web pages). Make the same change there, update the scenarios in Code/nebulae/tests/scenarios/ that call what changed, and run Code/nebulae/run_tests.sh in WSL. A changed trace goes to tests/expected/ only after checking the difference by hand."
printf '{"hookSpecificOutput":{"hookEventName":"PostToolUse","additionalContext":"%s"}}\n' "$msg"
