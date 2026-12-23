@ECHO OFF
REM ============================================================================
REM CUI demo build (MSVC x64, 0CRT, Direct2D/DComp)
REM
REM   build.cmd            增量构建 (只重编有变动的文件)
REM   build.cmd clean      清理对象与产物
REM
REM 构建图在 build.mk (NMAKE)。本脚本只负责: 载入 VS 环境、生成头文件
REM 清单 build\headers.mk、调用 nmake、校验 0CRT 并列出产物。
REM ============================================================================
SETLOCAL EnableDelayedExpansion
CD /D "%~dp0"

SET "VCVARS="
FOR %%V IN (18,2022,2019) DO (
    IF NOT DEFINED VCVARS IF EXIST "C:\Program Files\Microsoft Visual Studio\%%V\Community\VC\Auxiliary\Build\vcvarsall.bat" SET "VCVARS=C:\Program Files\Microsoft Visual Studio\%%V\Community\VC\Auxiliary\Build\vcvarsall.bat"
    IF NOT DEFINED VCVARS IF EXIST "C:\Program Files\Microsoft Visual Studio\%%V\Professional\VC\Auxiliary\Build\vcvarsall.bat" SET "VCVARS=C:\Program Files\Microsoft Visual Studio\%%V\Professional\VC\Auxiliary\Build\vcvarsall.bat"
    IF NOT DEFINED VCVARS IF EXIST "C:\Program Files\Microsoft Visual Studio\%%V\Enterprise\VC\Auxiliary\Build\vcvarsall.bat" SET "VCVARS=C:\Program Files\Microsoft Visual Studio\%%V\Enterprise\VC\Auxiliary\Build\vcvarsall.bat"
)
IF NOT DEFINED VCVARS (
    ECHO [cui] vcvarsall.bat not found - install Visual Studio C++ tools
    EXIT /B 1
)
CALL "%VCVARS%" x64 >NUL
IF ERRORLEVEL 1 (
    ECHO [cui] failed to load VS environment
    EXIT /B 1
)

IF NOT EXIST bin MKDIR bin
IF NOT EXIST build MKDIR build
IF NOT EXIST build\obj MKDIR build\obj

SET "FXC=%WindowsSdkVerBinPath%x64\fxc.exe"
IF NOT EXIST "%FXC%" (
    ECHO [cui] fxc.exe not found - install Windows SDK
    EXIT /B 1
)

IF /I "%~1"=="clean" (
    nmake /NOLOGO /f build.mk clean || GOTO :err
    EXIT /B 0
)

REM 头文件清单: 头文件变动时 nmake 会重编全部对象
SET "HDRS="
FOR /R src %%H IN (*.h *.hpp) DO SET "HDRS=!HDRS! %%H"
FOR /R samples %%H IN (*.h *.hpp) DO SET "HDRS=!HDRS! %%H"
> "build\headers.mk" ECHO HEADERS =!HDRS!

REM 资源清单与 rc: 绝对路径嵌入 build\app_res.zip (规避 rc 相对路径歧义).
REM 路径用正斜杠: rc 字符串会把 \a \b 之类当转义序列.
SET "RESFILES="
FOR /R res\app %%R IN (*) DO SET "RESFILES=!RESFILES! %%R"
> "build\res.mk" ECHO RES_FILES =!RESFILES!
SET "RESZIP=%CD:\=/%/build/app_res.zip"
> "build\app_res.rc" ECHO #define IDR_APP_RES 101
>> "build\app_res.rc" ECHO IDR_APP_RES RCDATA "!RESZIP!"

REM 第一阶段: 并行编译 (pcompile 内部用 cl /MP 并发).
REM 第二阶段: 新 nmake 进程只做链接, 重新读取对象时间戳.
nmake /NOLOGO /f build.mk "FXC=%FXC%" pcompile || GOTO :err
nmake /NOLOGO /f build.mk "FXC=%FXC%" link || GOTO :err

ECHO.
FOR %%E IN (bin\cui_demo.exe bin\cui_minimal.exe bin\cui_advanced.exe bin\cui_multi.exe bin\cui_mvvm.exe bin\cui_scroll.exe bin\cui_tabs.exe bin\cui_icons.exe bin\cui_controls.exe bin\cui_overlays.exe bin\cui_textarea.exe bin\cui_datepicker.exe bin\cui_net.exe bin\cui_net_test.exe bin\cui_image.exe bin\cui_ws_server.exe bin\cui_udp.exe bin\cui_hls_live.exe bin\cui_sniffer.exe bin\cui_gfx_rich_test.exe bin\cui_md_test.exe bin\cui_md_ui_test.exe bin\cui_md_math_test.exe bin\cui_gfx_math_test.exe bin\cui_markdown.exe bin\cui_nav.exe bin\cui_nav_test.exe bin\cui_pagination.exe bin\cui_pagination_test.exe bin\cui_layout_test.exe bin\cui_grid.exe bin\cui_grid_test.exe bin\cui_color_test.exe bin\cui_theme_editor.exe bin\cui_theme_edit_test.exe bin\cui_gallery.exe bin\cui_webview.exe bin\cui_svgedit.exe bin\cui_gfx_path_test.exe bin\cui_svg_test.exe bin\cui_svg_edit_test.exe bin\cui_qrcode_test.exe bin\cui_ring_progress_test.exe bin\cui_designer.exe bin\cui_service.exe bin\cui_svc_test.exe bin\cui_designer_test.exe bin\cui_code_edit_test.exe bin\cui_code_intel_test.exe bin\cui_scaffold_test.exe bin\cui_form_test.exe bin\cui_res_test.exe bin\cui_zip.exe bin\cui_zipres.exe bin\cui_gfx_video_test.exe) DO (
    dumpbin /imports %%E | findstr /i "msvcrt ucrtbase api-ms-win-crt" >NUL
    IF ERRORLEVEL 1 (
        ECHO [OK] no CRT dependency: %%E
    ) ELSE (
        ECHO [cui] CRT dependency detected - 0CRT build broken: %%E
        GOTO :err
    )
)
ECHO === BUILD OK ===
FOR %%I IN (bin\cui_demo.exe bin\cui_minimal.exe bin\cui_advanced.exe bin\cui_multi.exe bin\cui_mvvm.exe bin\cui_scroll.exe bin\cui_tabs.exe bin\cui_icons.exe bin\cui_controls.exe bin\cui_overlays.exe bin\cui_textarea.exe bin\cui_datepicker.exe bin\cui_net.exe bin\cui_net_test.exe bin\cui_image.exe bin\cui_ws_server.exe bin\cui_udp.exe bin\cui_hls_live.exe bin\cui_sniffer.exe bin\cui_gfx_rich_test.exe bin\cui_md_test.exe bin\cui_md_ui_test.exe bin\cui_md_math_test.exe bin\cui_gfx_math_test.exe bin\cui_markdown.exe bin\cui_nav.exe bin\cui_nav_test.exe bin\cui_pagination.exe bin\cui_pagination_test.exe bin\cui_layout_test.exe bin\cui_grid.exe bin\cui_grid_test.exe bin\cui_color_test.exe bin\cui_theme_editor.exe bin\cui_theme_edit_test.exe bin\cui_gallery.exe bin\cui_webview.exe bin\cui_svgedit.exe bin\cui_gfx_path_test.exe bin\cui_svg_test.exe bin\cui_svg_edit_test.exe bin\cui_qrcode_test.exe bin\cui_ring_progress_test.exe bin\cui_designer.exe bin\cui_service.exe bin\cui_svc_test.exe bin\cui_designer_test.exe bin\cui_code_edit_test.exe bin\cui_code_intel_test.exe bin\cui_scaffold_test.exe bin\cui_form_test.exe bin\cui_res_test.exe bin\cui_zip.exe bin\cui_zipres.exe bin\cui_gfx_video_test.exe) DO ECHO Output: %%~fI (%%~zI bytes)
EXIT /B 0

:err
ECHO === BUILD FAILED ===
EXIT /B 1
