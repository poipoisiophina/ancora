@echo off
rem Builds the ancora driver with MSVC (the driver interface needs the MSVC
rem C++ ABI; MinGW mismatches struct-return vcalls).
rem   build_driver.bat         logic only: driver\ancora\logic\ancora_logic.dll
rem                            (hot reloaded by the running driver, no restart)
rem   build_driver.bat all     also the loader driver_ancora.dll (needs SteamVR closed),
rem                            the panel and the ancora_probe/ancora_reader tools in src\bin
rem Both run the driver tests (test\ancora_test.cpp) and the logic glue tests
rem (test\ancora_logic_test.cpp) first; "all" also runs the panel self test. Any
rem failure stops the build, so package.bat never packs it.
rem Fetches the OpenVR SDK into external\openvr first if it is missing: a pinned
rem release, checked by its commit id, since its openvr_api.dll ships in the installer.
setlocal
cd /d %~dp0
set "OPENVR_TAG=v2.15.6"
set "OPENVR_COMMIT=0924064316de3effbcd1acf1e309182a2deb1c05"
where git >nul 2>nul || (echo git not found, install git & exit /b 1)
rem fetched by its commit id rather than the tag name: the exact files, and no
rem "tag is not a commit" warning that a shallow clone of the annotated tag gives
if not exist external\openvr\headers\openvr_driver.h (
    echo fetching OpenVR SDK %OPENVR_TAG% into external\openvr
    if exist external\openvr rmdir /s /q external\openvr
    mkdir external\openvr || exit /b 1
    git -C external\openvr init -q || exit /b 1
    git -C external\openvr remote add origin https://github.com/ValveSoftware/openvr.git || exit /b 1
    git -C external\openvr fetch -q --depth 1 origin %OPENVR_COMMIT% || exit /b 1
    git -C external\openvr -c advice.detachedHead=false checkout -q FETCH_HEAD || exit /b 1
)
set "GOT_COMMIT="
for /f "delims=" %%c in ('git -C external\openvr rev-parse HEAD 2^>nul') do set "GOT_COMMIT=%%c"
if /i not "%GOT_COMMIT%"=="%OPENVR_COMMIT%" (
    echo external\openvr is not OpenVR SDK %OPENVR_TAG% ^(commit %OPENVR_COMMIT%^), found "%GOT_COMMIT%"
    echo delete external\openvr and build again to fetch the pinned SDK
    exit /b 1
)
rem locate MSVC with vswhere, which Visual Studio installs under %ProgramFiles(x86)%
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo vswhere not found, install Visual Studio Build Tools with C++ & exit /b 1)
set "VSINSTALL="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (echo no Visual Studio install with the C++ x64 tools found & exit /b 1)
rem no Visual Studio telemetry: vcvars64.bat otherwise starts vctip.exe, which
rem outlives the build (GitHub ends it as an orphan process after the job)
set "VSCMD_SKIP_SENDTELEMETRY=1"
rem vcvars64.bat calls vswhere by name; its folder is not always on PATH
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
rem which compiler built this, so a CI log can be compared with a local build
echo MSVC %VCToolsVersion% from %VSINSTALL%
rem start from clean outputs: intermediates always, every built binary for "all"
if exist driver\obj rmdir /s /q driver\obj
if /i "%1"=="all" (
    if exist driver\ancora\bin rmdir /s /q driver\ancora\bin
    if exist driver\ancora\logic rmdir /s /q driver\ancora\logic
    if exist gui\bin rmdir /s /q gui\bin
    if exist src\bin rmdir /s /q src\bin
    echo removed old build outputs
)
if not exist driver\obj mkdir driver\obj
if not exist driver\ancora\logic mkdir driver\ancora\logic
rem driver side tests first (test\ancora_test.cpp): a failing test stops the build
rem before any dll is copied or deployed into a running SteamVR
cl /nologo /std:c++17 /O2 /EHsc /MT /W3 /Fodriver\obj\ test\ancora_test.cpp /Fe:driver\obj\ancora_test.exe >nul || (echo driver tests did not compile & exit /b 1)
driver\obj\ancora_test.exe > driver\obj\ancora_test.log
if %errorlevel% neq 0 (
    rem every line but the passes: each FAIL with the values printed under it, and the count
    findstr /v /b /c:"PASS " driver\obj\ancora_test.log
    echo driver tests failed, nothing built or deployed, full output in driver\obj\ancora_test.log
    exit /b 1
)
for /f "delims=" %%l in ('findstr /c:"test(s)" driver\obj\ancora_test.log') do echo driver tests: %%l
rem logic glue tests (test\ancora_logic_test.cpp): ancora_logic.cpp with a fake host, its
rem callbacks driven the way the loader drives them, also from several threads; own
rem temp folder, shared memory and lock names, so a running SteamVR is not touched
cl /nologo /std:c++17 /O2 /EHsc /MT /W3 /Iexternal\openvr\headers /Fodriver\obj\ test\ancora_logic_test.cpp /Fe:driver\obj\ancora_logic_test.exe /link /NOIMPLIB /NOEXP >nul || (echo logic tests did not compile & exit /b 1)
driver\obj\ancora_logic_test.exe > driver\obj\ancora_logic_test.log
if %errorlevel% neq 0 (
    findstr /v /b /c:"PASS " driver\obj\ancora_logic_test.log
    echo logic tests failed, nothing built or deployed, full output in driver\obj\ancora_logic_test.log
    exit /b 1
)
for /f "delims=" %%l in ('findstr /c:"test(s)" driver\obj\ancora_logic_test.log') do echo logic tests: %%l
set CL_OPTS=/nologo /std:c++17 /O2 /EHsc /MT /LD /W3 /Iexternal\openvr\headers /Fodriver\obj\
rem build to obj first, then copy, so the loader never sees a half written dll
cl %CL_OPTS% driver\src\ancora_logic.cpp /Fe:driver\obj\ancora_logic.dll /link /NOIMPLIB /NOEXP || exit /b 1
copy /y driver\obj\ancora_logic.dll driver\ancora\logic\ancora_logic.dll >nul || exit /b 1
echo built driver\ancora\logic\ancora_logic.dll
rem deploy to the installed driver too, so the running loader hot reloads it
set INSTALLED=%LOCALAPPDATA%\ancora\driver\ancora\logic
if exist "%INSTALLED%" copy /y driver\obj\ancora_logic.dll "%INSTALLED%\ancora_logic.dll" >nul && echo deployed to %INSTALLED%
if /i not "%1"=="all" exit /b 0
if not exist driver\ancora\bin\win64 mkdir driver\ancora\bin\win64
cl %CL_OPTS% driver\src\driver_ancora.cpp /Fe:driver\obj\driver_ancora.dll /link /NOIMPLIB /NOEXP || exit /b 1
copy /y driver\obj\driver_ancora.dll driver\ancora\bin\win64\driver_ancora.dll >nul || exit /b 1
echo built driver\ancora\bin\win64\driver_ancora.dll
rem loader id: SHA-256 of everything that decides whether a running SteamVR can stay while
rem setup replaces the logic dll and the panel (hot update): the loader sources, its driver
rem manifest, the SteamVR registration code and manifest, and the pinned OpenVR SDK. Shipped
rem as loader.id; setup compares the installed one with the new one, so it holds for any
rem jump between versions: any change in between gives another id, and setup then asks to
rem close SteamVR and registers again. .gitattributes pins these files to LF, so every
rem checkout hashes alike
(for %%f in (driver\src\driver_ancora.cpp driver\src\ancora_host_api.h driver\src\ancora_staged.h driver\ancora\driver.vrdrivermanifest gui\src\ancora_steamvr.h gui\ancora.vrmanifest) do @"%SystemRoot%\System32\certutil.exe" -hashfile %%f SHA256 | findstr /v ":") > driver\obj\loader.id
>> driver\obj\loader.id echo openvr %OPENVR_COMMIT%
for /f "delims=" %%i in (driver\obj\loader.id) do echo loader id %%i
rem control panel (no OpenVR dependency)
if not exist gui\bin mkdir gui\bin
rem version: one place, the installer script's AppVersion; the panel shows it on Diagnostics
set "ANCORA_VER="
for /f "tokens=3" %%v in ('findstr /b /c:"#define AppVersion" packaging\ancora.iss') do set "ANCORA_VER=%%~v"
if not defined ANCORA_VER (echo no AppVersion in packaging\ancora.iss & exit /b 1)
> driver\obj\ancora_version.h echo #define ANCORA_VERSION L"%ANCORA_VER%"
echo version %ANCORA_VER%
rem two programs from the same panel code: ancora.exe, which ships, and ancora_dev.exe with
rem the self test, the previews and the icon writer (gui\dev), which never does. That one is a
rem debug build: not optimized, debug runtime with its checks (_DEBUG, iterators, /RTC1:
rem stack and unset variables), symbols in gui\bin\ancora_dev.pdb
set "PANEL_CL=/nologo /c /std:c++17 /utf-8 /EHsc /W3 /DUNICODE /D_UNICODE /Idriver\obj /Fodriver\obj\"
cl %PANEL_CL% /O2 /MT gui\src\ancora_panel.cpp || exit /b 1
cl %PANEL_CL% /Od /MTd /D_DEBUG /RTC1 /Zi /Fddriver\obj\ancora_dev_cl.pdb gui\dev\ancora_dev.cpp || exit /b 1
set "DEV_LINK=/nologo /SUBSYSTEM:WINDOWS /DEBUG:FULL /INCREMENTAL:NO /PDB:gui\bin\ancora_dev.pdb /OUT:gui\bin\ancora_dev.exe"
set "PANEL_LIBS=d2d1.lib dwrite.lib windowscodecs.lib shell32.lib user32.lib gdi32.lib ole32.lib"
rem the panel draws its own icon: write it as an .ico, then link with it embedded
rem as resource 1, so Explorer and Settings > Apps show it (the installer uses it too)
link %DEV_LINK% driver\obj\ancora_dev.obj %PANEL_LIBS% || exit /b 1
gui\bin\ancora_dev.exe --icon-ico "%~dp0driver\obj\ancora.ico" || exit /b 1
> driver\obj\ancora.rc echo 1 ICON "ancora.ico"
rem every panel language file goes in as an RCDATA resource; the panel finds them by
rem enumerating RCDATA, so adding gui\lang\xx.xml is all a new language needs
for %%f in (gui\lang\*.xml) do >> driver\obj\ancora.rc echo "%%~nf" RCDATA "../../gui/lang/%%~nxf"
pushd driver\obj
rc /nologo /fo ancora.res ancora.rc || (popd & exit /b 1)
popd
link /nologo /SUBSYSTEM:WINDOWS /OUT:gui\bin\ancora.exe driver\obj\ancora_panel.obj driver\obj\ancora.res %PANEL_LIBS% || exit /b 1
link %DEV_LINK% driver\obj\ancora_dev.obj driver\obj\ancora.res %PANEL_LIBS% || exit /b 1
copy /y gui\ancora.vrmanifest gui\bin\ >nul
echo built gui\bin\ancora.exe, gui\bin\ancora_dev.exe
rem nothing of gui\dev in the program that ships: gui\src includes none of it, and a tag from
rem the made up release list is in ancora_dev.exe, so the search works, and not in ancora.exe
findstr /i /r /c:"#include.*dev[/_]" gui\src\*.h gui\src\*.cpp && (echo gui\src includes gui\dev code & exit /b 1)
findstr /m /c:"v0.3.0-draft" gui\bin\ancora_dev.exe >nul || (echo the gui\dev marker is gone, update this check & exit /b 1)
findstr /m /c:"v0.3.0-draft" gui\bin\ancora.exe >nul && (echo gui\dev code got into ancora.exe & exit /b 1)
rem the program that ships starts and runs a command
if exist driver\obj\smoke rmdir /s /q driver\obj\smoke
mkdir driver\obj\smoke
copy /y driver\ancora\ancora.ini driver\obj\smoke\ >nul || exit /b 1
gui\bin\ancora.exe --profile-save check --root "%~dp0driver\obj\smoke" >nul || (echo ancora.exe does not run & exit /b 1)
gui\bin\ancora.exe --profiles --root "%~dp0driver\obj\smoke" | findstr /c:"check" >nul || (echo ancora.exe does not save & exit /b 1)
rem panel self test: ini files, the Tune page flow and every language file
gui\bin\ancora_dev.exe --selftest > driver\obj\panel_test.log
if %errorlevel% neq 0 (
    findstr /v /b /c:"PASS " driver\obj\panel_test.log
    echo panel self test failed, full output in driver\obj\panel_test.log
    exit /b 1
)
for /f "delims=" %%l in ('findstr /c:"failure(s)" driver\obj\panel_test.log') do echo panel self test: %%l
rem diagnostic tools: they use the OpenVR client api, so the SDK's openvr_api.dll
rem goes next to them, with the reader's manifest and bindings
if exist src\bin rmdir /s /q src\bin
mkdir src\bin\bindings
for %%t in (probe reader) do (
    cl /nologo /std:c++17 /O2 /EHsc /MT /W3 /Iexternal\openvr\headers /Fodriver\obj\ ^
       src\%%t.cpp /Fe:src\bin\ancora_%%t.exe /link external\openvr\lib\win64\openvr_api.lib || exit /b 1
)
copy /y external\openvr\bin\win64\openvr_api.dll src\bin\ >nul || exit /b 1
copy /y ancora.vrmanifest src\bin\ >nul || exit /b 1
copy /y bindings\*.json src\bin\bindings\ >nul || exit /b 1
echo built src\bin\ancora_probe.exe, src\bin\ancora_reader.exe
