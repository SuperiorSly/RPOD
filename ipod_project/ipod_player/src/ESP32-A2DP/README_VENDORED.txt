ESP32-A2DP (Phil Schatzmann) - Bluetooth A2DP source/sink library, Apache License 2.0 (see LICENSE).

Vendored (copied into this project) so the build never depends on the Library Manager version.
Source: the patched copy from https://github.com/AhmadTchnology/Ipod_DIY (MIT License),
which is upstream pschatzmann/ESP32-A2DP at commit 7da8b6e plus the three stability patches in
MYPOD_PATCH.diff (streaming starts right after the link comes up, restarts if the earphones pause it).

Do not update this folder from the Library Manager - the patches would be lost.
