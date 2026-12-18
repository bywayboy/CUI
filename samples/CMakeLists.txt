# ============================================================================
# CUI samples - 各 exe 链接根 CMakeLists.txt 定义的 static lib。
# 目标名与 build.mk 的 bin\cui_*.exe 一一对应。
# ============================================================================

set(COMDLG_LIBS comdlg32)
set(SVC_LIBS wtsapi32 userenv)

# --- GUI 样例 --------------------------------------------------------------
cui_target(cui_demo       WIN32 "cui" "${CUI_ROOT}/src/demo.c;${APP_ICON_RES}"           "")
cui_target(cui_minimal    WIN32 "cui" "${CUI_ROOT}/samples/minimal.c;${APP_ICON_RES}"    "")
cui_target(cui_advanced   WIN32 "cui" "${CUI_ROOT}/samples/advanced.c;${APP_ICON_RES}"   "")
cui_target(cui_multi      WIN32 "cui" "${CUI_ROOT}/samples/multiwindow.c;${APP_ICON_RES}" "")
cui_target(cui_mvvm       WIN32 "cui" "${CUI_ROOT}/samples/mvvm.c;${APP_ICON_RES}"      "")
cui_target(cui_scroll     WIN32 "cui" "${CUI_ROOT}/samples/scrollview.c;${APP_ICON_RES}" "")
cui_target(cui_tabs       WIN32 "cui" "${CUI_ROOT}/samples/tabs.c;${APP_ICON_RES}"      "")
cui_target(cui_icons      WIN32 "cui" "${CUI_ROOT}/samples/icons.c;${APP_ICON_RES}"     "")
cui_target(cui_controls   WIN32 "cui" "${CUI_ROOT}/samples/controls.c;${APP_ICON_RES}"  "")
cui_target(cui_overlays   WIN32 "cui" "${CUI_ROOT}/samples/overlays.c;${APP_ICON_RES}"  "")
cui_target(cui_textarea   WIN32 "cui" "${CUI_ROOT}/samples/textarea.c;${APP_ICON_RES}"  "")
cui_target(cui_terminal   WIN32 "cui" "${CUI_ROOT}/samples/terminal.c;${APP_ICON_RES}"  "comdlg32")
cui_target(cui_datepicker WIN32 "cui" "${CUI_ROOT}/samples/datepicker.c;${APP_ICON_RES}" "")
cui_target(cui_net        WIN32 "cui" "${CUI_ROOT}/samples/net.c;${APP_ICON_RES}"       "")
cui_target(cui_image      WIN32 "cui" "${CUI_ROOT}/samples/image.c;${APP_ICON_RES}"     "")
cui_target(cui_ws_server  WIN32 "cui" "${CUI_ROOT}/samples/ws_server.c;${APP_ICON_RES}" "")
cui_target(cui_udp        WIN32 "cui" "${CUI_ROOT}/samples/udp.c;${APP_ICON_RES}"       "")
cui_target(cui_nav        WIN32 "cui" "${CUI_ROOT}/samples/nav.c;${APP_ICON_RES}"       "")
cui_target(cui_pagination WIN32 "cui" "${CUI_ROOT}/samples/pagination.c;${APP_ICON_RES}" "")
cui_target(cui_grid       WIN32 "cui" "${CUI_ROOT}/samples/grid.c;${APP_ICON_RES}"      "")

# DXGI 录屏 + NVENC + HLS 直播; nvEncodeAPI.h 走 third_party/nvenc, 动态加载 DLL
cui_target(cui_hls_live WIN32 "cui"
  "${CUI_ROOT}/samples/hls_live.c;${APP_ICON_RES}" "dxguid")

cui_target(cui_sniffer WIN32 "cui"
  "${CUI_ROOT}/samples/sniffer.c;${APP_ICON_RES}" "")

cui_target(cui_zipres WIN32 "cui"
  "${CUI_ROOT}/samples/zipres.c;${APP_RES_RES}" "")

set(GALLERY_SRC "${CUI_ROOT}/samples/gallery.c;${CUI_ROOT}/samples/gallery_docs.c;${CUI_ROOT}/samples/gallery_icons.c;${CUI_ROOT}/samples/gallery_index.c;${CUI_ROOT}/samples/gallery_index_data.c;${APP_ICON_RES}")
cui_target(cui_gallery WIN32 "cui" "${GALLERY_SRC}" "")

cui_target(cui_webview WIN32 "cui"
  "${CUI_ROOT}/samples/webview.c;${APP_ICON_RES}" "")
add_custom_command(TARGET cui_webview POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy "${CUI_ROOT}/samples/webview_test.html"
          "${CUI_ROOT}/bin/webview_test.html" VERBATIM)

cui_target(cui_svgedit WIN32 "cui" "${CUI_ROOT}/samples/svgedit.c;${APP_ICON_RES}" "${COMDLG_LIBS}")

cui_target(cui_designer WIN32
  "cui"
  "${APP_ICON_RES}" "${COMDLG_LIBS}")

cui_target(cui_theme_editor WIN32 "cui"
  "${CUI_ROOT}/samples/theme_editor.c;${APP_ICON_RES}" "${COMDLG_LIBS}")

cui_target(cui_markdown WIN32 "cui"
  "${CUI_ROOT}/samples/markdown.c;${MD_ICON_RES}" "${COMDLG_LIBS}")

# --- 文件监控演示 (CONSOLE) ------------------------------------------------
cui_target(cui_filetail "" "cui" "${CUI_ROOT}/samples/filetail.c" "")

# --- 进程启停事件演示 (CONSOLE, 需管理员) ----------------------------------
cui_target(cui_procevents "" "cui" "${CUI_ROOT}/samples/procevents.c" "")

# --- 服务宿主 (CONSOLE) ----------------------------------------------------
cui_target(cui_service "" "cui" "${CUI_ROOT}/samples/service.c" "${SVC_LIBS}")
