
## Build from PowerShell

Requires Visual Studio 2022 Build Tools with x64 C++, Windows SDK, OBS 33.0.3 headers and obs.lib, the corresponding frontend header and Qt 6 MSVC x64 development files. The script targets the standard Build Tools location. Run from the checkout with a fresh output directory. Set the SDK and QT variables to your development kits. SDK must contain include/obs-module.h and obs.lib. No other plugin is linked or required.

~~~powershell
$source = $PWD.Path
$env:SDK = "C:\SDKs\obs-33.0.3"
$env:QT = "C:\SDKs\Qt6"
$build = New-Item -ItemType Directory (Join-Path $env:TEMP ("AimerSense-" + [guid]::NewGuid()))
Push-Location $build.FullName
$env:FRONTEND = $PWD.Path
curl.exe -fsSL https://raw.githubusercontent.com/obsproject/obs-studio/33.0.3/frontend/api/obs-frontend-api.h -o obs-frontend-api.h
& "$source\build.cmd"
Get-Item .\aimer-sense.dll
Pop-Location
~~~

The build runs the native checks before linking. For the optional replay harness, use an x64 Visual Studio developer command prompt in the repository root. Feed it 60 fps footage through a binary pipe in cmd.exe.

~~~bat
cl /nologo /EHsc /std:c++20 /O2 /MD replay-test.cpp
ffmpeg -v error -i input.mp4 -vf "fps=60,scale=1664:936" -an -pix_fmt nv12 -f rawvideo - | replay-test.exe 5 150 40
~~~

The arguments set the number of sampling starts, simulated minimum OCR delay in milliseconds and selectivity. Each start repeats the same footage. The harness reports save decisions without exporting files.
