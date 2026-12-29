@echo off
setlocal
cd /d "%~dp0.."
if not defined VSCMD_VER (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
)
if not defined VSCMD_VER call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x86 -host_arch=x64 -no_logo
if not "%VSCMD_ARG_TGT_ARCH%"=="x86" exit /b 2
if not exist Output\Tests\Host mkdir Output\Tests\Host
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /W4 /Isrc tests\Host.cpp /FoOutput\Tests\Host\ /FeOutput\Tests\Host\gta_sa.exe
if errorlevel 1 exit /b 1
set "ASI=%CD%\Output\Release\FastDL.asi"
if not exist "%ASI%" exit /b 2
set "SAMP=%LOCALAPPDATA%\mp.open.launcher\samp"
Output\Tests\Host\gta_sa.exe "%SAMP%\0.3.DL\samp.dll" "%ASI%" 1
if errorlevel 1 exit /b 1
if exist "%SAMP%\0.3.7-R3\samp.dll" Output\Tests\Host\gta_sa.exe "%SAMP%\0.3.7-R3\samp.dll" "%ASI%" 0
exit /b %errorlevel%
