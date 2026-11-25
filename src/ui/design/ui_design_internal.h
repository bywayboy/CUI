/*
 * ui_design_internal.h - ui_design 拆分后的内部共享声明
 *
 * 公共 API 仍在 ui/ui_design.h; 这里只放多模块协作需要的
 * 分配器、动态字符串、模型/IO/布局 helper, 不对外暴露.
 */
#ifndef CUI_UI_DESIGN_INTERNAL_H
#define CUI_UI_DESIGN_INTERNAL_H

#include <windows.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "ui/ui_design.h"
#include "ui/ui_frame.h"
#include "ui/ui_layout.h"
#include "ui/ui_widgets.h"

/* 0CRT 字符串/格式化 shim */
void *malloc(size_t n);
void free(void *p);
int sprintf(char *buf, const char *fmt, ...);
int snprintf(char *buf, size_t cap, const char *fmt, ...);
int vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
double atof_local(const char *s);

/* 基础分配 (ui_design_util.c) */
void *dn_alloc(size_t n);
void *dn_realloc(void *p, size_t n);
void dn_free(void *p);
char *dn_strdup(const char *s);

/* 动态字符串 (ui_design_util.c) */
typedef struct UiDStr {
	char *p;
	int n, cap;
	int failed;
} UiDStr;

void ds_init(UiDStr *s);
void ds_free(UiDStr *s);
void ds_add(UiDStr *s, const char *text);
void ds_addf(UiDStr *s, const char *fmt, ...);

/* 模型内部 helper (ui_design_model.c) */
int dn_reserve(void **arr, int *cap, int need, size_t elem);
void dn_free_radio_group_strings(UiDesignRadioGroup *g);
int dn_group_id_taken(const UiDesignDoc *doc, int owner, const char *id,
	int skip);
char *dn_group_unique_id(const UiDesignDoc *doc, int owner,
	const char *base, int skip);

/* 文件读写 (ui_design_io.c) */
char *dn_read_utf8(const wchar_t *path, int *outLen);
int dn_write_utf8(const wchar_t *path, const char *text, int len);

/* 布局内部 helper (ui_design_layout.c) */
float dn_clampf(float v, float lo, float hi);
float dn_tabs_header_h(int variant);
void dn_inset(UiRect r, const float *pad, UiRect *out);

#endif