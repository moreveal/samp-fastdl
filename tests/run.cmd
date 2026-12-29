@echo off
setlocal
cd /d "%~dp0.."
if not defined VSCMD_VER (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
)
if not defined VSCMD_VER call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x86 -host_arch=x64 -no_logo
if not "%VSCMD_ARG_TGT_ARCH%"=="x86" exit /b 2
if not exist Output\Tests mkdir Output\Tests
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /W4 /Isrc tests\Downloads.cpp ^
  src\FastDL.cpp src\Settings.cpp src\download\DownloadPool.cpp src\samp\SampSymbols.cpp ^
  /FoOutput\Tests\ /FeOutput\Tests\Downloads.exe
if errorlevel 1 exit /b 1
python tests\server.py Output\Tests\Downloads.exe %*
exit /b %errorlevel%
