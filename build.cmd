@echo off
setlocal
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 || exit /b
set "src=%~dp0"
cl /nologo /EHsc /std:c++20 /O2 /MD "%src%checks.cpp" || exit /b
checks.exe || exit /b
rc /nologo /fo aimer-version.res "%src%version.rc" || exit /b
echo LIBRARY obs-frontend-api.dll >frontend.def
echo EXPORTS >>frontend.def
for %%i in (streaming_active recording_active add_dock_by_id remove_dock get_main_window add_tools_menu_qaction add_event_callback remove_event_callback replay_buffer_active replay_buffer_save get_replay_buffer_output get_last_replay) do echo obs_frontend_%%i >>frontend.def
if not exist asfrontend101.lib lib /nologo /machine:x64 /def:frontend.def /out:asfrontend101.lib || exit /b
cl /nologo /EHsc /std:c++20 /O2 /MD /Zc:__cplusplus /permissive- /utf-8 /LD /DNOMINMAX /DWIN32_LEAN_AND_MEAN %1 /I"%SDK%\include" /I"%FRONTEND%" /I"%QT%\include" /I"%QT%\include\QtCore" /I"%QT%\include\QtGui" /I"%QT%\include\QtWidgets" "%src%plugin.cpp" /link /out:aimer-sense.dll aimer-version.res "%SDK%\obs.lib" asfrontend101.lib /LIBPATH:"%QT%\lib" Qt6Widgets.lib Qt6Core.lib Qt6Gui.lib Xinput9_1_0.lib winhttp.lib version.lib





