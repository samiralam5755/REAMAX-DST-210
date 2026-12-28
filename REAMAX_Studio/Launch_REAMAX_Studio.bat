@echo off
title REAMAX Studio Launcher
set "DIR=%~dp0"
set "URL=http://127.0.0.1:8123/REAMAX_Studio.html"

where python >nul 2>nul
if %errorlevel%==0 (
  powershell -NoProfile -Command "try { $t = New-Object Net.Sockets.TcpClient('127.0.0.1',8123); $t.Close(); exit 0 } catch { exit 1 }" >nul 2>nul
  if errorlevel 1 (
    start "REAMAX Studio Local Server" /min python -m http.server 8123 --bind 127.0.0.1 --directory "%DIR:~0,-1%"
    timeout /t 1 /nobreak >nul
  )
) else (
  set "URL=file:///%DIR:\=/%REAMAX_Studio.html"
)

if exist "%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe" (
  start "" "%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe" --app="%URL%" --window-size=1280,820
  exit /b 0
)
if exist "%ProgramFiles%\Microsoft\Edge\Application\msedge.exe" (
  start "" "%ProgramFiles%\Microsoft\Edge\Application\msedge.exe" --app="%URL%" --window-size=1280,820
  exit /b 0
)
if exist "%ProgramFiles%\Google\Chrome\Application\chrome.exe" (
  start "" "%ProgramFiles%\Google\Chrome\Application\chrome.exe" --app="%URL%" --window-size=1280,820
  exit /b 0
)
if exist "%ProgramFiles(x86)%\Google\Chrome\Application\chrome.exe" (
  start "" "%ProgramFiles(x86)%\Google\Chrome\Application\chrome.exe" --app="%URL%" --window-size=1280,820
  exit /b 0
)
start "" "%URL%"
