# ============================================================================
# CUI - CMake build (MSVC x64, 0CRT)
#
# 多 CMakeLists.txt 方案:
#   CMakeLists.txt         根: 0CRT 约定 + 公共函数 + fxc/资源 + 核心 static lib
#   samples/CMakeLists.txt 各样例 exe (链接 core lib)
#   tests/CMakeLists.txt   headless 测试 exe + CTest 注册
#
# 0CRT 做法参考 D:\go\WanjiaStation-Duilib\SmartControl:
#   - 去 /EHsc /GR, C++ 加 /EHs-c- /GR- /D_HAS_EXCEPTIONS=0
#   - CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded (不要 /MD)
#   - /NODEFAULTLIB /ENTRY:startup, crtstub.c 提供 startup/CRT 桩
#   - 禁 LTO (INTERPROCEDURAL_OPTIMIZATION OFF)
#
# 用法 (需 MSVC x64 环境, 可从 VS Developer Prompt 进入):
#   cmake -S . -B build-cmake -G Ninja
#   cmake --build build-cmake
# ============================================================================

cmake_minimum_required(VERSION 3.25)
if(POLICY CMP0184)
  cmake_policy(SET CMP0184 NEW)
endif()
project(CUI LANGUAGES C CXX RC)

# VS 方案按目录分组, 避免几十个项目平铺。
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(NOT MSVC)
  message(FATAL_ERROR "CUI requires MSVC (0CRT / /ENTRY:startup / fxc are MSVC-specific)")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# --- 0CRT: 去掉 CMake/MSVC 注入的异常与 RTTI (参考 SmartControl) -----------
string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
string(REPLACE "/GR"   "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
# project() 后强制清 cache (已有的 build 目录可能残留旧值)。
foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
  set(CMAKE_C_FLAGS_${_cfg} "" CACHE STRING "" FORCE)
  set(CMAKE_CXX_FLAGS_${_cfg} "" CACHE STRING "" FORCE)
endforeach()
# 优化级别按配置区分: Debug 用 /Od 保证断点落在源码行, 其余用 CUI 固定的 /O1。
# 静态运行时: 不引入 /MD; link 再由 /NODEFAULTLIB 排除 CRT。
# Debug 链接必须带 /DEBUG 才会生成 pdb, 否则无法下断点。
set(CMAKE_EXE_LINKER_FLAGS_DEBUG "/DEBUG" CACHE STRING "" FORCE)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
# VS 的 BasicRuntimeChecks=EnableFastChecks 会注入 /RTC1, 与 /O1 冲突 (D8016)。
# CMake 4.0+ 用它控制; 置空 = 所有配置都不启用运行时检查。
set(CMAKE_MSVC_RUNTIME_CHECKS "")
set(CMAKE_C_STANDARD_LIBRARIES "")
set(CMAKE_CXX_STANDARD_LIBRARIES "")

set(CUI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")

# --- 公共编译选项 -----------------------------------------------------------
# 必须是 list (每个 flag 独立传给 cl): 拼成一个带空格的字符串会被 CMake
# 当成单个参数加引号, cl 解析不了 /utf-8 等 -> C2001/D9002。
set(CUI_COPTS
  $<$<NOT:$<CONFIG:Debug>>:/O1> $<$<CONFIG:Debug>:/Od>
  /Oi- /GS- /Gy /Gs32768 /W3 /utf-8 /wd4244 /wd4996
  /DNO_CRT_NO_DEFAULTLIB /D_WIN32_WINNT=0x0A00 /DUNICODE /D_UNICODE)

set(CUI_SYS_LIBS
  kernel32 user32 gdi32 d2d1 dwrite d3d11 dxgi dcomp ole32 uuid advapi32
  shell32 imm32 winmm ws2_32 secur32 crypt32 bcrypt iphlpapi windowscodecs dwmapi
  mfplat mfreadwrite mfuuid mf dxguid)
set(CUI_LINK_OPTS /NODEFAULTLIB /ENTRY:startup /OPT:REF /OPT:ICF /Brepro /MANIFEST:NO)

# 按配置分目录 (Debug/Release/...), 避免互相覆盖; 用 $<CONFIG> 让 VS 生成标准大小写。
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CUI_ROOT}/bin/$<CONFIG>")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib/$<CONFIG>")

set(CUI_INCLUDE_DIRS
  "${CUI_ROOT}" "${CUI_ROOT}/src" "${CUI_ROOT}/samples"
  "${CUI_ROOT}/src/ui" "${CUI_ROOT}/src/ui/design" "${CUI_ROOT}/src/ui/form"
  "${CUI_ROOT}/src/gfx" "${CUI_ROOT}/src/lib" "${CMAKE_BINARY_DIR}/gen")

# 给 lib 或 exe 套上 0CRT 约定 (lib 只需编译选项, exe 还要 link/subsystem)
function(cui_configure tgt)
  # VS 方案里按 CMakeLists 所在目录分 folder: samples / tests / 根。
  get_filename_component(_cui_folder "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
  set_property(TARGET ${tgt} PROPERTY FOLDER "${_cui_folder}")
  target_compile_options(${tgt} PRIVATE ${CUI_COPTS})
  target_compile_options(${tgt} PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:/EHs-c- /GR- /D_HAS_EXCEPTIONS=0>)
  target_include_directories(${tgt} PUBLIC ${CUI_INCLUDE_DIRS})
  set_property(TARGET ${tgt} PROPERTY INTERPROCEDURAL_OPTIMIZATION OFF)
  set_property(TARGET ${tgt} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
  set_property(TARGET ${tgt} PROPERTY INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL OFF)
  set_property(TARGET ${tgt} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO OFF)
endfunction()

# cui_target(<name> <WIN32|CONSOLE> "<libs>" "<sources>" "<extra libs>")
# 用 set 变量保存 list 再传给 add_executable: 直接把 "a;b;c" 作为函数实参
# 会被展开成多个形参, 导致参数错位 (CMake 函数按实参个数而非引号分组)。
macro(cui_target _name _subsystem _libs _src _extra)
  set(_cui_src ${_src})
  set(_cui_libs ${_libs})
  set(_cui_extra ${_extra})
  # 注意: macro 是文本替换, 直接写 if(_subsystem ...) 会被替换成
  # if(WIN32 ...) —— 而 WIN32 是 CMake 内置变量(Windows 上恒为 1),
  # 条件永远为假, 所有 GUI 目标都会链成 Console 并弹出控制台窗口。
  # 必须先加引号转成字符串常量再比较。
  set(_cui_gui 0)
  if("${_subsystem}" STREQUAL "WIN32")
    set(_cui_gui 1)
  endif()
  if(_cui_gui)
    add_executable(${_name} WIN32 ${_cui_src})
  else()
    add_executable(${_name} ${_cui_src})
  endif()
  cui_configure(${_name})
  if(_cui_gui)
    target_link_options(${_name} PRIVATE ${CUI_LINK_OPTS} /SUBSYSTEM:WINDOWS)
  else()
    target_link_options(${_name} PRIVATE ${CUI_LINK_OPTS} /SUBSYSTEM:CONSOLE)
  endif()
  target_link_libraries(${_name} PRIVATE ${_cui_libs} ${CUI_SYS_LIBS} ${_cui_extra})
  add_dependencies(${_name} cui_app_res)
endmacro()

# --- 源查找: 与 build.mk 的对象名一一对应 (basename 唯一, 已核对) -----------
file(GLOB_RECURSE CUI_ALL_SOURCES CONFIGURE_DEPENDS
  "${CUI_ROOT}/src/*.c" "${CUI_ROOT}/src/*.cpp"
  "${CUI_ROOT}/samples/*.c" "${CUI_ROOT}/tests/*.c" "${CUI_ROOT}/tools/*.c")

function(cui_src out)
  set(_r "")
  foreach(_n IN LISTS ARGN)
    set(_found "")
    foreach(_s IN LISTS CUI_ALL_SOURCES)
      get_filename_component(_b "${_s}" NAME_WE)
      if(_b STREQUAL _n)
        set(_found "${_s}")
        break()
      endif()
    endforeach()
    if(NOT _found)
      message(FATAL_ERROR "CUI: source for object '${_n}' not found")
    endif()
    list(APPEND _r "${_found}")
  endforeach()
  set(${out} ${_r} PARENT_SCOPE)
endfunction()

# --- 生成: fxc 着色器头 ----------------------------------------------------
set(CUI_GEN "${CMAKE_BINARY_DIR}/gen")
file(MAKE_DIRECTORY "${CUI_GEN}")
find_program(FXC_EXE NAMES fxc.exe)
if(NOT FXC_EXE)
  file(GLOB _fxc_candidates "C:/Program Files (x86)/Windows Kits/10/bin/*/x64/fxc.exe")
  if(_fxc_candidates)
    list(SORT _fxc_candidates)
    list(GET _fxc_candidates -1 FXC_EXE)
  endif()
endif()
if(NOT FXC_EXE)
  message(FATAL_ERROR "CUI: fxc.exe not found (install Windows SDK)")
endif()
set(GRAIN_H "${CUI_GEN}/grain_cso.h")
add_custom_command(OUTPUT "${GRAIN_H}"
  COMMAND "${FXC_EXE}" /nologo /T ps_4_0 /E main /Fh "${GRAIN_H}" /Vn g_grainCso
          "${CUI_ROOT}/src/gfx/grain.hlsl"
  DEPENDS "${CUI_ROOT}/src/gfx/grain.hlsl"
  VERBATIM)
add_custom_target(cui_grain DEPENDS "${GRAIN_H}")
set_property(TARGET cui_grain PROPERTY FOLDER "CUI")

# --- 单源文件特殊 flags ----------------------------------------------------
set_source_files_properties("${CUI_ROOT}/src/gfx/gfx_d2d.cpp"
  PROPERTIES OBJECT_DEPENDS "${GRAIN_H}")
set_source_files_properties("${CUI_ROOT}/src/lib/mem_avx2.c"
  PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
set_source_files_properties("${CUI_ROOT}/src/ui/ui_webview.c"
  PROPERTIES COMPILE_OPTIONS "/I${CUI_ROOT}/third_party/webview2/include")

# --- 单一核心 static lib --------------------------------------------------
# 所有库源码编成一个 cui.lib; /OPT:REF 会剔除未引用对象, 拆成多个 lib
# 只会在 VS 方案里多出一批同名 _obj 项目, 没有收益。
cui_src(CUI_SRC
  edit log crtstub heap ui_anim ui_context ui_layout ui_grid
  ui_frame ui_timer ui_ime ui_paint ui_theme ui_widgets ui_icon ui_popup
  ui_tooltip ui_controls ui_select ui_menu ui_feecard ui_design_util ui_design_model ui_design_json
  ui_design_io ui_form_layout ui_design_runtime ui_design_codegen ui_dialog ui_textarea ui_code_edit ui_button_group
  ui_toast ui_loading ui_input ui_app ui_shadow ui_color_select ui_qrcode ui_ring_progress ui_progress
  ui_scroll ui_tab ui_nav ui_pagination ui_datetime ui_datepicker ui_fx ui_image
  term_vt ui_term term_ptty
  net_base net_tcp net_dns net_tls net_http net_ws net_udp net_file net_etw net_mon net_hls net_hls_mux ui_net net_ws_server
  net_tls_server gfx_d2d mem_avx2 svg_doc ui_svg_edit gfx_rich gfx_math ui_md_parse
  ui_md_highlight ui_md md_math ui_webview ui_theme_edit ui_code_completion ui_c_symbols res_crc
  res_deflate res_inflate res_zip res_zipwrite ui_res ui_res_ui svc_util svc_log
  svc_host svc_process svc_pool designer_util designer_undo designer_file designer_props designer_ops
  designer_paint designer_canvas designer_panels designer_input designer_app designer_scaffold designer_code ui_design_heavy
  gfx_video)
add_library(cui STATIC ${CUI_SRC})
cui_configure(cui)
add_dependencies(cui cui_grain)

# --- 资源 (图标 .res 与 app_res.zip -> .res) -------------------------------
set(APP_ICON_RES "${CUI_GEN}/cui_app.res.obj")
add_custom_command(OUTPUT "${APP_ICON_RES}"
  COMMAND "${CMAKE_RC_COMPILER}" /nologo /fo "${APP_ICON_RES}" "${CUI_ROOT}/res/cui_app.rc"
  WORKING_DIRECTORY "${CUI_ROOT}/res"
  DEPENDS "${CUI_ROOT}/res/cui_app.rc" "${CUI_ROOT}/res/cui_app.ico" VERBATIM)

set(MD_ICON_RES "${CUI_GEN}/cui_markdown.res.obj")
add_custom_command(OUTPUT "${MD_ICON_RES}"
  COMMAND "${CMAKE_RC_COMPILER}" /nologo /fo "${MD_ICON_RES}" "${CUI_ROOT}/res/cui_markdown.rc"
  WORKING_DIRECTORY "${CUI_ROOT}/res"
  DEPENDS "${CUI_ROOT}/res/cui_markdown.rc" "${CUI_ROOT}/res/cui_markdown.ico" VERBATIM)

# zip 打包工具 (先建, app_res.zip 依赖它)
cui_src(ZIP_TOOL_SRC crtstub mem_avx2 res_crc res_deflate res_zipwrite zip_pack)
add_executable(cui_zip ${ZIP_TOOL_SRC})
cui_configure(cui_zip)
target_link_options(cui_zip PRIVATE ${CUI_LINK_OPTS} /SUBSYSTEM:CONSOLE)
target_link_libraries(cui_zip PRIVATE kernel32 shell32)

# 画廊全局搜索索引生成器: 扫公开头文件 -> samples\gallery_index_data.c
#   bin\cui_gen_api.exe --check   漂移门禁 (表过期时非零退出)
cui_src(GEN_API_SRC crtstub mem_avx2 ui_c_symbols gen_api_index)
cui_target(cui_gen_api "" "cui" "${GEN_API_SRC}" "")

set(APP_ZIP "${CUI_GEN}/app_res.zip")
set(APP_RES_RC "${CUI_GEN}/app_res.rc")
set(APP_RES_RES "${CUI_GEN}/app_res.res.obj")
file(GLOB_RECURSE RES_APP_FILES CONFIGURE_DEPENDS "${CUI_ROOT}/res/app/*")
file(TO_CMAKE_PATH "${APP_ZIP}" APP_ZIP_FWD)
file(WRITE "${APP_RES_RC}" "#define IDR_APP_RES 101\nIDR_APP_RES RCDATA \"${APP_ZIP_FWD}\"\n")
add_custom_command(OUTPUT "${APP_ZIP}"
  COMMAND $<TARGET_FILE:cui_zip> --root "${CUI_ROOT}/res/app" --out "${APP_ZIP}" --mtime fixed
  DEPENDS cui_zip ${RES_APP_FILES} VERBATIM)
add_custom_command(OUTPUT "${APP_RES_RES}"
  COMMAND "${CMAKE_RC_COMPILER}" /nologo /fo "${APP_RES_RES}" "${APP_RES_RC}"
  DEPENDS "${APP_RES_RC}" "${APP_ZIP}" VERBATIM)
# custom command 输出跨子目录引用时不会自动继承规则, 用 target 显式挂接。
add_custom_target(cui_app_res DEPENDS "${APP_RES_RES}" "${APP_ICON_RES}" "${MD_ICON_RES}")
set_property(TARGET cui_app_res PROPERTY FOLDER "CUI")

# --- 子目录: samples / tests -----------------------------------------------
enable_testing()
add_subdirectory(samples)
add_subdirectory(tests)
