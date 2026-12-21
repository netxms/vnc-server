---
worth: later
where: winvnc/winvnc/getinfo.cpp
added: 2026-12-16
---
# Vendored Dtwinver is kept for one OS string

`Dtwinver.cpp`/`Dtwinver.h` (vendored, several thousand lines) is used only by `getinfo()`, which writes an OS description for the pre-connect window (`vncDesktop`, `mytext22`). Most of Dtwinver is for Windows CE, DOS and Win16 (`COSVERSION_CE`, `COSVERSION_DOS`, `COSVERSION_WIN16`), and the matching `case COSVersion::Dos`, `Windows3x` and `WindowsCE` branches in `getinfo()` cannot run. The dead-code cleanup left both alone because Dtwinver is third-party code.

A small helper based on `RtlGetVersion` and the registry `DisplayVersion` could replace both files. Open question that decides the value: does any viewer or user depend on the exact text `getinfo()` makes now (edition names, service pack, processor type)? If not, the replacement is cheap; if yes, the new helper must copy that format.
