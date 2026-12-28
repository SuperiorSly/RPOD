# iPod Song Downloader (Windows 10/11, 64-bit)

A small Windows app that searches for songs, converts them to iPod-friendly MP3s with
the right ID3 tags and cover art, and places them in `music\` on your SD card.

## Install (for the person receiving the file)

1. Double-click `iPodSongDownloader_Setup.exe`.
2. Click Next a few times (you can choose whether to add a Desktop shortcut).
3. Click **Install**, then **Launch iPod Song Downloader**.

**Windows SmartScreen:** because this installer is not code-signed, Windows may show
"Windows protected your PC" / "Unknown publisher". Click **More info**, then
**Run anyway**. This is normal for a small unsigned personal program.

Nothing else needs to be installed: Python, ffmpeg and yt-dlp are all bundled.

## Use

1. Put the SD card in a USB card reader. The app auto-selects it when there is exactly
   one removable drive. Use **Refresh** if you plug it in later.
2. Search for a song or artist (YouTube is the default), pick another source, or paste a link.
3. Click a result to check and edit **Song name**, **Artist / band** and **Album**
   before downloading. The app automatically finds the album and its cover art and
   uses the album cover instead of the video thumbnail. Uncheck **Use album cover**
   in the details panel (or in Settings) if you prefer the video thumbnail, or click
   **Change cover** to pick your own image. Click **Play 30 s** to preview.
4. Click **Download** (or tick several results and click **Download selected**).
   Files are prepared on the PC first, tagged, then moved to `<card>:\music\`.
5. Use **On the card** to edit details, rename, delete or preview songs already on the card.
6. Use **Eject safely** before unplugging the card.

The app never formats your card and never touches the `ipod` folder on it.
It only writes `.mp3` files into `music\` and keeps
the full `/music/Artist - Title.mp3` path within 70 characters.

Settings and logs are stored in `%APPDATA%\iPodSongDownloader` (not on the card).
The **Update downloader** button in Settings updates yt-dlp in place without a new installer.

## Legal

Only download music you have the right to use, such as your own purchases, free or
royalty-free music, and content that allows downloads. You are responsible for what
you download.

## Build the installer yourself

On Windows 10/11 64-bit with Python 3.10+:

```bat
pip install -r requirements.txt
build_installer.bat
```

`build_installer.bat` installs Inno Setup if it is missing, generates `resources\icon.ico`
if needed, copies `ffmpeg.exe` from `imageio-ffmpeg` if needed, builds the app with
PyInstaller `--onedir` into `dist_build\`, and compiles
`dist_installer\iPodSongDownloader_Setup.exe`.

Run tests with `python -m pytest -q`.
