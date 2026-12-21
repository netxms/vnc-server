---
worth: yes
added: 2026-12-16
---
# Commented-out code remains after the dead-code cleanup

The dead-code cleanup removed preprocessor-dead branches, `#if 0` blocks and unused symbols, but left the commented-out code. Many single `//` lines are old statements such as `//vnclog.Print(...)`, and many `/* ... */` blocks hold whole old implementations. Most of it is in `vncclient.cpp`, `vncdesktop.cpp`, `vncclient.h`, `vsocket.cpp`, `winvnc.cpp` and `rfbRegion_win32.cpp`.

Review each match because the pattern also finds real comments such as `// Now send the message;`. Start with `grep -rnE '^[[:space:]]*//[[:space:]]*[A-Za-z_(*&].*[;{}][[:space:]]*$' winvnc common rdr rfb` and `grep -rn '^[[:space:]]*/\*' winvnc common rdr rfb`, skipping the vendored `lzo/` and `Dtwinver.*`.
