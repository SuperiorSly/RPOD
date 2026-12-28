"""Install Inno Setup 6 for the current user if ISCC.exe is not already present."""
from __future__ import annotations

import os
import subprocess
import tempfile
from pathlib import Path

import requests

URL = "https://github.com/jrsoftware/issrc/releases/download/is-6_7_3/innosetup-6.7.3.exe"
DEST = Path(os.environ.get("LOCALAPPDATA", str(Path.home() / "AppData" / "Local"))) / "Programs" / "Inno Setup 6"


def main():
    if (DEST / "ISCC.exe").is_file():
        return
    out = Path(tempfile.gettempdir()) / "innosetup-6.7.3.exe"
    print(f"Downloading {URL} ...")
    r = requests.get(URL, timeout=120)
    r.raise_for_status()
    out.write_bytes(r.content)
    print("Installing Inno Setup silently for the current user ...")
    subprocess.run([str(out), "/VERYSILENT", "/NORESTART", "/CURRENTUSER", f"/DIR={DEST}"], check=True)


if __name__ == "__main__":
    main()
