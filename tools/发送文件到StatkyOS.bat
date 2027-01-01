@echo off
chcp 65001 >nul
set "ARG=%~1"
if "%ARG%"=="" (
  echo 请把要发送给 StatkyOS 的文件夹或文件拖到这里，然后按回车：
  set /p "ARG=> "
)
if not defined ARG exit /b
set "FOLDER=%ARG:"=%"
if exist "%FOLDER%\*" goto start
for %%F in ("%FOLDER%") do set "FOLDER=%%~dpF"
:start
python "%~dp0transfer_server.py" "%FOLDER%"
if errorlevel 1 pause
