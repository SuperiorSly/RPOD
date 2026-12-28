@echo off
setlocal
cd /d "%~dp0"
echo === Building iPod Song Downloader installer ===

where python >nul 2>nul
if errorlevel 1 (
  echo Python 3 was not found in PATH. Install Python 3.10+ from python.org and re-run.
  exit /b 1
)

python -c "import customtkinter, PIL, mutagen, yt_dlp, psutil, requests, PyInstaller" >nul 2>nul
if errorlevel 1 goto install_deps
goto deps_ok

:install_deps
echo Installing Python dependencies...
python -m pip install -r requirements.txt
if errorlevel 1 exit /b 1

:deps_ok
if not exist "resources\icon.ico" python make_icon.py
if not exist "resources\ffmpeg.exe" goto get_ffmpeg
goto ffmpeg_ok

:get_ffmpeg
echo Fetching bundled ffmpeg.exe from imageio-ffmpeg...
python -c "import imageio_ffmpeg, shutil; shutil.copyfile(imageio_ffmpeg.get_ffmpeg_exe(), r'resources\ffmpeg.exe')"
if errorlevel 1 exit /b 1

:ffmpeg_ok
set "ISCC="
if exist "%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not defined ISCC if exist "%ProgramFiles%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles%\Inno Setup 6\ISCC.exe"
if not defined ISCC if exist "%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if defined ISCC goto iscc_found

echo Installing Inno Setup 6 (current user, no admin required)...
python install_inno.py
if errorlevel 1 exit /b 1
if exist "%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if not defined ISCC (
  echo Could not find or install Inno Setup.
  exit /b 1
)

:iscc_found
echo Using Inno Setup: %ISCC%

echo Running PyInstaller (--onedir)...
python -m PyInstaller --noconfirm --clean --onedir --windowed ^
  --name "iPod Song Downloader" ^
  --icon "%CD%\resources\icon.ico" ^
  --add-data "%CD%\resources\icon.ico;resources" ^
  --add-data "%CD%\resources\ffmpeg.exe;resources" ^
  --collect-all yt_dlp ^
  --collect-data customtkinter ^
  --hidden-import customtkinter ^
  --hidden-import mutagen ^
  --exclude-module pytest ^
  --distpath dist_build ^
  --workpath build_tmp ^
  --specpath build_tmp ^
  main.py
if errorlevel 1 exit /b 1

if not exist "dist_installer" mkdir "dist_installer"
echo Compiling installer...
"%ISCC%" /Q installer.iss
if errorlevel 1 exit /b 1

echo.
echo Done: %~dp0dist_installer\iPodSongDownloader_Setup.exe
for %%F in ("dist_installer\iPodSongDownloader_Setup.exe") do echo Size: %%~zF bytes
endlocal
