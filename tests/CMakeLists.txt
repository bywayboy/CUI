# ============================================================================
# CUI tests - headless 断言 exe + CTest 注册。退出码 0 = 全通过。
# ============================================================================

set(SVC_LIBS wtsapi32 userenv)

cui_target(cui_net_test           "" "cui" "${CUI_ROOT}/tests/net_test.c"               "")
cui_target(cui_file_test          "" "cui" "${CUI_ROOT}/tests/file_test.c"              "")
cui_target(cui_etw_test           "" "cui" "${CUI_ROOT}/tests/etw_test.c"               "")
cui_target(cui_hls_test           "" "cui" "${CUI_ROOT}/tests/net_hls_test.c"           "")
cui_target(cui_gfx_rich_test      "" "cui" "${CUI_ROOT}/tests/gfx_rich_test.c"   "")
cui_target(cui_gfx_math_test      "" "cui" "${CUI_ROOT}/tests/gfx_math_test.c"   "")
cui_target(cui_gfx_path_test      "" "cui" "${CUI_ROOT}/tests/gfx_path_test.c"          "")
cui_target(cui_md_test            "" "cui" "${CUI_ROOT}/tests/md_test.c"         "")
cui_target(cui_md_ui_test         "" "cui" "${CUI_ROOT}/tests/md_ui_test.c"      "")
cui_target(cui_md_math_test       "" "cui" "${CUI_ROOT}/tests/md_math_test.c"           "")
cui_target(cui_md_highlight_test  "" "cui" "${CUI_ROOT}/tests/md_highlight_test.c"      "")
cui_target(cui_nav_test           "" "cui" "${CUI_ROOT}/tests/ui_nav_test.c"            "")
cui_target(cui_pagination_test    "" "cui" "${CUI_ROOT}/tests/ui_pagination_test.c"     "")
cui_target(cui_layout_test        "" "cui" "${CUI_ROOT}/tests/ui_layout_test.c"         "")
cui_target(cui_grid_test          "" "cui" "${CUI_ROOT}/tests/ui_grid_test.c"           "")
cui_target(cui_color_test         "" "cui" "${CUI_ROOT}/tests/ui_color_test.c"          "")
cui_target(cui_theme_edit_test    "" "cui" "${CUI_ROOT}/tests/ui_theme_edit_test.c" "")
cui_target(cui_svg_test           "" "cui" "${CUI_ROOT}/tests/svg_test.c"               "")
cui_target(cui_svg_edit_test      "" "cui" "${CUI_ROOT}/tests/svg_edit_test.c"          "")
cui_target(cui_feecard_test       "" "cui" "${CUI_ROOT}/tests/feecard_test.c"           "")
cui_target(cui_qrcode_test        "" "cui" "${CUI_ROOT}/tests/qrcode_test.c"            "")
cui_target(cui_ring_progress_test "" "cui" "${CUI_ROOT}/tests/ring_progress_test.c"     "")
cui_target(cui_designer_test      "" "cui" "${CUI_ROOT}/tests/designer_test.c"          "")
cui_target(cui_code_edit_test     "" "cui" "${CUI_ROOT}/tests/code_edit_test.c"         "")
cui_target(cui_terminal_test      "" "cui" "${CUI_ROOT}/tests/terminal_test.c"          "comdlg32")
cui_target(cui_shadow_test        "" "cui" "${CUI_ROOT}/tests/ui_shadow_test.c"        "")
cui_target(cui_popup_test         "" "cui" "${CUI_ROOT}/tests/ui_popup_test.c"         "")
cui_target(cui_code_intel_test    "" "cui" "${CUI_ROOT}/tests/code_intel_test.c" "")
set(SCAFFOLD_SRC "${CUI_ROOT}/samples/design/designer_scaffold.c;${CUI_ROOT}/tests/scaffold_test.c")
cui_target(cui_scaffold_test "" "cui" "${SCAFFOLD_SRC}" "")
cui_target(cui_design_runtime_test "" "cui" "${CUI_ROOT}/tests/design_runtime_test.c"   "")
set(FORM_SRC "${CUI_ROOT}/src/lib/crtstub.c;${CUI_ROOT}/src/lib/mem_avx2.c;${CUI_ROOT}/src/ui/form/ui_form_layout.c;${CUI_ROOT}/tests/form_test.c")
cui_target(cui_form_test "" "" "${FORM_SRC}" "kernel32")
cui_target(cui_svc_test           "" "cui" "${CUI_ROOT}/tests/svc_test.c"   "${SVC_LIBS}")
cui_target(cui_res_test           "" "cui" "${CUI_ROOT}/tests/res_test.c;${APP_RES_RES}" "")
cui_target(cui_gfx_video_test     "" "cui" "${CUI_ROOT}/tests/gfx_video_test.c"          "")

foreach(_t
  cui_net_test cui_file_test cui_etw_test cui_hls_test cui_gfx_rich_test cui_gfx_math_test cui_gfx_path_test
  cui_md_test cui_md_ui_test cui_md_math_test cui_md_highlight_test
  cui_nav_test cui_pagination_test cui_layout_test cui_grid_test cui_color_test
  cui_theme_edit_test cui_svg_test cui_svg_edit_test cui_feecard_test
  cui_qrcode_test cui_ring_progress_test cui_designer_test cui_code_edit_test
  cui_code_intel_test cui_scaffold_test cui_design_runtime_test cui_form_test
  cui_terminal_test cui_shadow_test cui_popup_test cui_svc_test cui_res_test
  cui_gfx_video_test)
  add_test(NAME ${_t} COMMAND $<TARGET_FILE:${_t}> WORKING_DIRECTORY "${CUI_ROOT}")
endforeach()
