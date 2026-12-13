@cd /d "%~dp0"
@if     "%1"=="tidy"    del /Q *.exe *.obj *.pdb *.ilk *.dll *.lib *.exp test_gpu.png test_cpu.png test_3d_gpu.png test_3d_cpu.png >nul 2>nul & rd /q /s .build >nul 2>nul & exit /b
@if     "%1"=="release" %0 /Ox /Oy /MT /DNDEBUG /GL /GF
@if     "%1"=="test"    call "%~f0" && replay.exe --test & exit /b
@if     "%1"=="shaders" python editor\tools\shaders.py & exit /b
@if     "%1"=="c2"      del /q c2.lib editor\engine\3rd\c2\x64\c2.lib editor\engine\3rd\c2\arm64\c2.lib >nul 2>nul & "%~f0" %2 %3 %4 %5 %6 %7 %8 %9
@if     "%1"=="3rd"     del /q 3rd.lib editor\engine\3rd\x64\3rd.lib editor\engine\3rd\arm64\3rd.lib >nul 2>nul & "%~f0" %2 %3 %4 %5 %6 %7 %8 %9

@rem Detect platform target (x86, x64 or arm64). We'll use the Developer Prompt's if we're in one, else this machine's
@set ARCH=%VSCMD_ARG_TGT_ARCH%
@if "%ARCH%"=="" set ARCH=%PROCESSOR_ARCHITECTURE%
@if defined PROCESSOR_ARCHITEW6432 if "%VSCMD_ARG_TGT_ARCH%"=="" set ARCH=%PROCESSOR_ARCHITEW6432%
@if /i "%ARCH%"=="AMD64" set ARCH=x64
@if /i "%ARCH%"=="ARM64" set ARCH=arm64

@rem Find Visual Studio (via vswhere, which is shipped with it) and set it up for that target
@where cl >nul 2>nul || (
  for /f "usebackq delims=" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -prerelease -property installationPath`) do @call "%%v\VC\Auxiliary\Build\vcvarsall.bat" %ARCH% >nul
  @where cl >nul 2>nul || (echo no Visual Studio C++ tools found & pause & exit /b 1)
)

@rem @todo: clang and gcc
@if /i "%ARCH%"=="x64" set FLAGS=/arch:AVX

@rem a new C² (its c2.h's size or date): the libraries made from the old one go, and it's built again below
@set C2IS=
@set C2WAS=
@for %%f in (editor\engine\3rd\c2\c2.h) do @set "C2IS=%%~zf %%~tf"
@if exist editor\engine\3rd\c2\%ARCH%\c2.txt set /p C2WAS=<editor\engine\3rd\c2\%ARCH%\c2.txt
@if not "%C2IS%"=="%C2WAS%" del /q c2.lib editor\engine\3rd\c2\%ARCH%\c2.lib >nul 2>nul

@rem the other libraries (3rd.lib) the same: any of their files' size or date
@set L3=editor\engine\3rd
@set L3IS=
@set L3WAS=
@setlocal enabledelayedexpansion
@for %%f in (editor\engine\3rdlib.c %L3%\stb\*.* %L3%\koi\*.* %L3%\webp\*.* %L3%\dr_libs\*.* %L3%\cgltf\*.* %L3%\minih264\*.* %L3%\monocypher\*.* %L3%\ufbx\*.*) do @set "L3IS=!L3IS!;%%~zf %%~tf"
@endlocal & set "L3IS=%L3IS%"
@if exist %L3%\%ARCH%\3rd.txt set /p L3WAS=<%L3%\%ARCH%\3rd.txt
@if not "%L3IS%"=="%L3WAS%" del /q 3rd.lib %L3%\%ARCH%\3rd.lib >nul 2>nul

@if not exist "SDL3.dll"       copy editor\engine\3rd\sdl3\%ARCH%\*.dll /y >nul
@if not exist "c2.lib"         copy editor\engine\3rd\c2\%ARCH%\*.lib /y >nul
@if not exist "3rd.lib" if exist %L3%\%ARCH%\3rd.lib copy %L3%\%ARCH%\3rd.lib /y >nul

@rem SDL3: editor\engine\3rd\sdl3\%ARCH%\SDL3.dll, linked through its SDL3.lib and copied beside replay.exe
@set SDL=editor\engine\3rd\sdl3\%ARCH%\SDL3.lib
@rem shrink binary
@set OPTSIZE=/Gy /Gw && set OPTLINK=/OPT:REF /OPT:ICF
@set WARN=/W3 /wd4244 /wd4267 /wd4305 /wd4996 /D_CRT_SECURE_NO_WARNINGS

@rem C² (editor\engine\3rd\c2: the compiler, and MIR, its JIT) as c2.lib, once (about a minute): `make tidy` builds it again.
@rem NDEBUG: MIR's internal checks are for its developers, and one trips on valid code
@if not exist c2.lib (
  if not exist .build mkdir .build
  cl /c /O2 /DNDEBUG /w /D_CRT_SECURE_NO_WARNINGS %FLAGS% editor\engine\c2lib.c editor\engine\3rd\c2\3rd\mir.c editor\engine\3rd\c2\3rd\mir-gen.c /Fo.build\ /nologo /MP || exit /b 1
  lib /nologo /OUT:c2.lib .build\c2lib.obj .build\mir.obj .build\mir-gen.obj || exit /b 1
  if not exist editor\engine\3rd\c2\%ARCH% mkdir editor\engine\3rd\c2\%ARCH%
  copy c2.lib editor\engine\3rd\c2\%ARCH%\ /y >nul
  >editor\engine\3rd\c2\%ARCH%\c2.txt echo %C2IS%
)

@rem the rest of editor\engine\3rd (pictures, sounds, models, text, videos, signatures: editor\engine\3rdlib.c, ufbx, Monocypher)
@rem as 3rd.lib, once, optimized whatever replay.exe is built with: `make 3rd` builds it again
@if not exist 3rd.lib (
  if not exist .build mkdir .build
  cl /c /O2 /Gy /Gw /DNDEBUG /w /D_CRT_SECURE_NO_WARNINGS /std:c11 /utf-8 %FLAGS% editor\engine\3rdlib.c %L3%\ufbx\ufbx.c %L3%\monocypher\monocypher.c %L3%\monocypher\monocypher-ed25519.c /Fo.build\ /nologo /MP || exit /b 1
  lib /nologo /OUT:3rd.lib .build\3rdlib.obj .build\ufbx.obj .build\monocypher.obj .build\monocypher-ed25519.obj || exit /b 1
  if not exist %L3%\%ARCH% mkdir %L3%\%ARCH%
  copy 3rd.lib %L3%\%ARCH%\ /y >nul
  >%L3%\%ARCH%\3rd.txt echo %L3IS%
)

@rem release (/DNDEBUG): no console window of its own (started from a console, it prints there: replay.c)
@set SUBSYS=CONSOLE
@echo.%* | findstr /C:"/DNDEBUG" >nul && set SUBSYS=WINDOWS

@rem One translation unit: replay.c includes the program's other .c files (each #undefs its own macros at its end)
cl %OPTSIZE% %* replay.c c2.lib 3rd.lib %FLAGS% /std:c11 /utf-8 %WARN% -Ieditor\engine\3rd %SDL% /Fe:replay_new.exe /nologo /link /SUBSYSTEM:%SUBSYS% /STACK:8388608 %OPTLINK% || exit /b 1

@rem replay.exe may be running (an editor, an assistant's server): Windows won't have it written, but it can be renamed: aside, till it ends
@del /q replay_was*.exe >nul 2>nul
@if exist replay.exe del /q replay.exe >nul 2>nul
@if exist replay.exe ren replay.exe replay_was%RANDOM%.exe
@ren replay_new.exe replay.exe
