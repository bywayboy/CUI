/*
 * designer_internal.h - 设计器应用外壳的内部共享状态
 *
 * Designer / g_d / 工具栏表与跨模块函数声明;
 * 入口 WinMain 在 designer_app.c, 这些符号只在本目录内使用.
 */
#ifndef CUI_SAMPLES_DESIGNER_INTERNAL_H
#define CUI_SAMPLES_DESIGNER_INTERNAL_H

#include <windows.h>
#include <commdlg.h>
#include <stdarg.h>
#include "ui/ui_app.h"
#include "ui/ui_layout.h"
#include "ui/ui_widgets.h"
#include "ui/ui_controls.h"
#include "ui/ui_input.h"
#include "ui/ui_select.h"
#include "ui/ui_popup.h"
#include "ui/ui_dialog.h"
#include "ui/ui_design.h"
#include "ui/ui_frame.h"
#include "ui/ui_nav.h"
#include "ui/ui_button_group.h"
#include "ui/ui_menu.h"
#include "ui/ui_tooltip.h"
#include "ui/ui_code_edit.h"
#include "ui/ui_code_completion.h"
#include "ui/ui_c_symbols.h"
#include "ui/ui_scroll.h"

int snprintf(char *buf, size_t cap, const char *fmt, ...);
int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);

typedef struct DToolItem {
	const char *label;
	int kind;
	int value;
	uint32_t cp;
} DToolItem;

/* 单选组不是节点类型, 用超出 UI_FN_* 范围的插入工具值表示. */
#define D_INSERT_RADIOGROUP 1000

#define TOP_H       40.0f
#define PALETTE_H   42.0f
#define STATUS_H    24.0f
#define LEFT_W      250.0f
#define RIGHT_W     330.0f
#define GAP         10.0f
#define ROW_H       24.0f
#define PROP_ROW_H  22.0f
#define PROP_SEC_H  24.0f
#define DW_W        1500
#define DH_H        920

typedef enum {
	DSEL_WINDOW = 0,
	DSEL_VIEW,
	DSEL_GROUP,
	DSEL_NODE,
	DSEL_RADIOGROUP   /* 虚拟单选组行 (元数据, 无节点索引) */
} DSelKind;

enum {
	DROW_NODE = 0,
	DROW_RADIOGROUP
};

enum {
	DPK_TEXT = 0,
	DPK_INT,
	DPK_FLOAT,
	DPK_ENUM,
	DPK_BOOL,
	DPK_READONLY,
	DPK_COLOR,
	DPK_MULTILINE
};

enum {
	DK_W_ID = 1, DK_W_NAME, DK_W_TITLE, DK_W_KIND, DK_W_GROUP,
	DK_W_W, DK_W_H, DK_W_MINW, DK_W_MINH, DK_W_THEME, DK_W_VIEW,
	DK_V_ID = 20, DK_V_NAME, DK_V_W, DK_V_H, DK_V_GROUP,
	DK_G_ID = 40, DK_G_NAME, DK_G_OUTC, DK_G_OUTH, DK_G_SYM,
	DK_N_ID = 80, DK_N_NAME, DK_N_TYPE,
	DK_N_WMODE, DK_N_W, DK_N_HMODE, DK_N_H, DK_N_GROW,
	DK_N_ALIGN, DK_N_TEXTALIGN, DK_N_TEXTVALIGN, DK_N_GAP, DK_N_PADL, DK_N_PADT, DK_N_PADR, DK_N_PADB,
	DK_N_X, DK_N_Y, DK_N_TEXT, DK_N_HINT, DK_N_OPTIONS, DK_N_VALUE,
	DK_N_CHECKED, DK_N_ENABLED, DK_N_VARIANT, DK_N_CLICK, DK_N_CHANGE,
	DK_N_GRIDCOLS, DK_N_GRIDROWS, DK_N_GRIDROW, DK_N_GRIDCOL,
	DK_N_ROWSPAN, DK_N_COLSPAN, DK_N_GRIDROWGAP, DK_N_GRIDCOLGAP,
	DK_N_GRIDCOLTRACKS, DK_N_RADIUS,
	DK_N_MODE, DK_N_READONLY, DK_N_COLOR, DK_N_SELECTED,
	DK_N_ECC, DK_N_BGCOLOR, DK_N_LOGOSRC, DK_N_LOGORATIO, DK_N_QRPAD,
	DK_N_RINGMAX, DK_N_RINGWIDTH, DK_N_PAGECOUNT, DK_N_ADDPAGE,
	DK_N_MARGINL, DK_N_MARGINT, DK_N_MARGINR, DK_N_MARGINB,
	DK_N_RADIOGROUP, DK_N_RADIOSELECTED,
	DK_N_SRC, DK_N_TIP, DK_N_VALUEMIN, DK_N_VALUEMAX,
	DK_N_PAGETOTAL, DK_N_PAGESIZE, DK_N_FIT, DK_N_SYNTAX,
	DK_N_MINW, DK_N_MAXW, DK_N_MINH, DK_N_MAXH,
	DK_N_TABANIM, DK_N_TABFADE, DK_N_TABREVERSE, DK_N_TABMS,
	DK_RG_ID = 200, DK_RG_NAME, DK_RG_ENABLED, DK_RG_SELECTED, DK_RG_CHANGE
};

enum {
	DNA_NEW = 1, DNA_OPEN, DNA_SAVE, DNA_SAVEAS, DNA_GENERATE, DNA_EXIT,
	DNA_UNDO, DNA_REDO, DNA_DUP, DNA_DEL, DNA_UP, DNA_DOWN,
	DNA_ADDWIN, DNA_ADDDLG, DNA_ADDPANEL, DNA_ADDGRP, DNA_GENALL, DNA_GENWIN,
	DNA_DESIGN, DNA_PREVIEW, DNA_SCAFFOLD, DNA_SCAFFOLD_NET, DNA_CODE,
	DNA_BUILD, DNA_RUN, DNA_RECENT, DNA_RECENT0
};

typedef struct DProp {
	int key;
	int kind;
	int sec;
	const char *label;
	char value[160];
	const char *valueRef;
} DProp;

typedef struct DDragItem {
	int idx;
	float x, y;
} DDragItem;

typedef struct DUndoSel {
	int kind, win, view, group, node, rg;
	int *set;
	int setN;
} DUndoSel;

typedef struct DTreeRow {
	UiRect rc;
	int idx;             /* DROW_NODE: 节点索引; DROW_RADIOGROUP: -1 */
	int kind;            /* DROW_* */
	int group;           /* DROW_RADIOGROUP: 单选组索引 */
} DTreeRow;

#define D_CODE_TAB_MAX 8
typedef struct DCodeTab {
	UiCodeEdit ce;
	UiCSymbolIndex symbols;
	UiCodeCompletion completion;
	UiCodeCandidate candidates[UI_CODE_COMPLETION_MAX];
	WCHAR *path;
	char title[160];
	int dirty;
	int editable;
	unsigned indexedRevision;
	double indexDeadline;
} DCodeTab;

#define D_FILE_MAX 24
typedef struct DFileItem {
	WCHAR path[600];
	char label[120];
	int editable;
} DFileItem;

typedef struct Designer Designer;

typedef struct Designer {
	UiApp *app;
	UiPopupManager pm;
	UiFormDoc doc;

	int selKind;
	int selWin;          /* 选中宿主 */
	int selView;         /* 当前画布/组件树视图 */
	int selGroup;
	int selNode;
	int selRadioGroup;   /* DSEL_RADIOGROUP: 单选组元数据索引, -1 无 */
	int *selSet;
	int selSetCap, selSetN;

	int dragListN, dragListCap;
	DDragItem *dragList;

	DTreeRow *treeRows;
	int treeRowN, treeRowCap;
	int treeDragIdx;
	int treeDropIdx;
	int treeDropMode;

	int marquee;
	float marqueeX0, marqueeY0, marqueeX1, marqueeY1;
	int snapX, snapY;
	float snapLineX, snapLineY;
	float zoom;
	float panX, panY;
	float viewTx, viewTy;
	UiRect winScreen;
	int panning;
	float panStartX, panStartY, panBaseX, panBaseY;

	int preview;
	UiDesignInstance inst;
	int instReady;
	int previewDialogTried;
	/* 预览跑在文档副本上: 运行时写入 (文本/选中/单选) 不会污染工程与撤销栈. */
	UiFormDoc previewDoc;
	int previewDocReady;
	int docRev;              /* 文档每变一次 +1, 预览据此重建副本 */
	int previewRev;

	UiInput propForm;
	UiTextArea propOptionsForm;
	int propField;
	int editActive, editKey, editApplied, editMultiline;
	char *editOrig;          /* 进入编辑时的原值 (UTF-8), ESC 回滚用 */
	int propDrag, propDragKey;
	float propDragX, propDragVal;
	int propDragIsInt;
	UiColorSelect propColor;   /* 属性面板颜色行 */
	int propColorReady;
	int propColorNode;
	UiColorSelect propColorBg; /* 二维码背景色行 */
	int propColorBgReady;
	int propColorBgNode;
	UiSelect propRgSelect;     /* Radio 的单选组下拉 */
	int propRgReady;
	int propRgNode;            /* 最近一次绘制下拉的 Radio 节点 */
	int propRgOwner;
	char *propRgPool;          /* 标签池 (UiSelect items 指向它) */
	const char **propRgItems;
	int *propRgMap;            /* 项 -> radioGroups 下标; -1 = 未分组 */
	int propRgN;
	unsigned propRgSig;
	int propRgSigValid;
	int propsTab;          /* 0=属性 1=组件表 */
	int palettePage;
	int propScroll;
	int propSection;
	int secCollapsed[6];
	int propContentH;
	int treeScroll;
	int treeContentH;

	UiNavBar nav;
	UiNavItem navRoot[5];
	UiNavItem navFile[9], navEdit[6], navProj[8], navView[3];
	UiNavItem navRecent[8];
	UiId navAct[34];
	int navActKind[34];
	int navActN;
	WCHAR *recent[8];
	int recentN;
	char recentLabel[8][260];
	UiMenu toolbarMenu;
	UiTooltip toolbarTip;
	UiMenuItem toolbarMenuItems[40];
	char toolbarMenuLabels[40][96];
	int toolbarMenuIdx[40];
	int toolbarMenuN;
	UiButtonGroup constraintW, constraintH, constraintAlign, constraintKind;
	UiButtonGroup multiAlign, multiDist;
	int insertType;

	/* 画布缓存 */
	int layoutReady;
	UiRect winRc;
	UiRect canvasRc;
	UiRect *rects;
	int rectCount;
	float canvasX, canvasY;

	/* 拖拽 */
	int dragging;          /* 0=无 1=移动 2=缩放 */
	int dragHandle;
	float dragStartX, dragStartY;
	float dragNodeX, dragNodeY, dragNodeW, dragNodeH;
	int dragMoved;
	int dragClickNode;
	int dragReorderParent, dragReorderPos;

	/* 撤销 */
	char *undo[40];
	DUndoSel undoSel[40];
	int undoN, undoPos;
	int undoSavedPos;        /* 最近一次保存/载入时的栈位置, 用于重算 dirty */

	/* 剪贴板 (子树 JSON) 与就地编辑 */
	char *clipboard;
	int editInline;          /* 1 = 编辑框覆盖在画布节点矩形上 */
	DWORD lastClickTime;
	int lastClickNode;

	char status[320];
	char error[320];
	WCHAR *lastDir;
	WCHAR *startupFile;

	int genPreview;
	UiDesignGenFile *genFiles;
	int genFileN;
	WCHAR *genDir;
	int titleDirty;

	/* 代码/输出面板 (多文件标签 + 构建输出) */
	DCodeTab codeTab[D_CODE_TAB_MAX];
	int codeTabN;
	int codeTabSel;       /* 活动文件标签, -1 = 无 */
	int codeIdSeq;        /* 标签编辑器 UiId 序号 (只增, 避免复用冲突) */
	UiCodeEdit codeOut;   /* 构建输出 (只读) */
	int codeOutReady;
	int codeReady;
	int codeOpen;
	int codeShowOutput;
	int codeFocusedMove;
	float codeH;

	/* 左侧文件/符号页 */
	int leftPage;         /* 0=设计 1=文件 2=符号 */
	DFileItem files[D_FILE_MAX];
	int fileN;
	UiInput symbolForm;
	UiButtonGroup symbolFilter;
	UiScrollView symbolScroll;
	UiScrollLayout symbolLayout;
	int *symbolMap;
	int symbolMapCap, symbolCount, symbolSelected;
	int symbolFocus;
	UiId symbolListId;
	UiRect symbolViewport;

	/* 构建 */
	HANDLE buildProc;
	HANDLE buildPipe;
	int buildRunning;
	int buildRun;
	char *buildLog;
	int buildLogLen, buildLogCap, buildLogTrunc;

	/* 属性/树行 */
	DProp *props;
	int propN, propCap;
	UiRect *propRowRc;
	int propRowCap;
	unsigned char *treeCollapsed;
	int treeCollapsedN;
	float leftW, rightW;     /* 可调面板宽度 */
	int panelDrag;           /* 0=无 1=左分隔条 2=右分隔条 */
	float panelDragX, panelDragBase;

	/* 自动备份 */
	double autosaveMs;
} Designer;
extern Designer g_d;
extern const DToolItem kToolbarItems[38];
#define D_TOOL_ITEM_N ((int)(sizeof(kToolbarItems) / sizeof(kToolbarItems[0])))

/* designer_util.c */
double d_atof(const char *s);
int d_atoi(const char *s);
void d_autosize_window(UiFormHost *w);
float d_clampf(float v, float lo, float hi);
void d_dir_of(const WCHAR *file, WCHAR *out, int cap);
const char *d_dp_mode_name(int m);
void d_error(const char *s);
void d_fmt(char *b, int cap, float v);
void d_fmt_color(char *b, int cap, unsigned c);
void d_inset(UiRect r, const float *pad, UiRect *out);
int d_option_count(const char *s);
unsigned d_parse_color(const char *s, unsigned fallback);
int d_reserve(void **ptr, int *cap, int need, size_t elem);
int d_sel_add(int idx);
void d_set_dir(WCHAR **dst, const WCHAR *file);
void d_status(const char *s);
char *d_strdup(const char *s);
float d_tabs_header_h(int variant);
int d_track_count(const char *s);
WCHAR *d_wide_alloc(const char *utf8);
wchar_t *d_wstrdup(const WCHAR *s);

/* designer_undo.c */
void d_after_edit(void);
void d_edit_cancel(void);
void d_edit_set_orig(const char *text);
char *d_edit_utf8_alloc(const UiEdit *e);
int d_mode_index(int mode);
void d_normalize_modes(void);
char *d_textarea_utf8_alloc(const UiTextArea *ta);
void d_undo_free(void);
void d_undo_push(void);
void d_undo_reset(void);
void d_undo_step(int redo);
void d_undo_command(int redo);
int d_view_root(void);
void d_doc_touch(void);

/* designer_file.c */
int d_confirm_discard(void);
void d_generate(void);
void d_generate_app(void);
void d_generate_app_net(void);
void d_generate_commit(void);
void d_generate_window(void);
void d_new_doc(void);
void d_open_file(void);
void d_preview_shutdown(void);
void d_preview_update(void);
void d_reset_selection(void);
void d_save_file(int saveAs);
void d_autosave_tick(double dtMs);
void d_autosave_clear(void);
int d_autosave_recover(void);
int d_atomic_write(const WCHAR *path, const char *data, int len);

/* designer_scaffold.c: 由 .cui 生成可编译的应用工程 (应用层, 不进 ui_design) */
enum {
	D_SCAFFOLD_UI = 0,      /* 纯 UI 应用 (UiApp 壳 + 设计器运行时) */
	D_SCAFFOLD_UI_NET = 1   /* UI + UiNet 应用 */
};
/* .cui 文件所在目录; 未保存/非法路径返回 -1. */
int d_scaffold_dir_from_file(const wchar_t *cuiPath, wchar_t *out, int cap);
/* .cui 文件名(不含扩展名) 的 UTF-8 形式; 供工程/exe 命名. */
int d_scaffold_name_from_file(const wchar_t *cuiPath, char *out, int cap);
int d_scaffold_exe_name(const char *name, char *out, int cap);
/* 事件 action 对应的生成桩函数名 (on_<ident>); 失败返回 0. */
int d_scaffold_event_fn(const char *action, char *out, int cap);
int d_scaffold_generate(const UiFormDoc *doc, const wchar_t *dir,
	const char *name, const wchar_t *cuiRoot, int kind,
	char *report, int cap);
/* 保存 .cui 并生成 UI 应用脚手架; 1 = 成功. */
int d_generate_app_prepare(void);
/* 构建用: 直接从内存文档生成脚手架, 不写 .cui, 不动撤销栈. */
int d_generate_app_build(void);
/* 定位 CUI 源码根 (设计器在 bin 或源码根运行). */
int d_scaffold_root_dir(WCHAR *out, int cap);

/* designer_props.c */
void d_build_props(void);
int d_del_radio_group(int gi);
void d_drag_begin(int primary);
int d_layout_item_at(int parent, int pos);
int d_layout_item_count(int parent);
int d_layout_parent(int idx);
int d_node_group_index(int idx);
int d_node_set_id(int idx, const char *id);
int d_parent_free(int parent);
void d_prop_apply_edit(void);
void d_prop_apply_text(int key, const char *text);
void d_prop_start_edit(int row);
UiFormRadioGroup *d_rg(int gi);
int d_rg_block_move(int gi, int dir);
int d_rg_block_span(int gi, int *parent, int *start, int *count);
void d_rg_combo_clear(void);
void d_rg_combo_commit(void);
int d_rg_combo_index(int owner, int curGroup);
int d_rg_count(void);
int d_rg_member_at(int gi, int ordinal);
int d_rg_member_count(int gi);
int d_rg_member_parent(int gi);
int d_rg_selected_node(int gi);
int d_rg_union_rect(int gi, UiRect *out);
const char *d_sec_title(int sec);
void d_sel_clear(void);
int d_sel_has(int idx);
void d_sel_radio_group(int gi);
int d_sel_radio_group_index(void);
void d_sel_single(int idx);
void d_sel_toggle(int idx);
UiFormNode *d_selnode(void);
UiFormRadioGroup *d_selrg(void);
UiFormView *d_selview(void);
const char *d_size_mode(int m);
void d_translate_layout_node(int idx, float dx, float dy);
char *d_unique_rg_id(int view, const char *base);

/* designer_ops.c */
void d_add_group(void);
void d_add_panel_host(void);
void d_add_view(void);
void d_add_window(int kind);
int d_append_radio(int gi, float x, float y);
int d_container_parent(void);
int d_copy_selection(void);
void d_cut_selection(void);
void d_del_selected(void);
void d_dup_node(void);
void d_grid_defaults(UiFormNode *n);
int d_has_selected_ancestor(int idx);
void d_init_added_node(int idx, int parent, int type, float x, float y);
void d_inline_edit_start(int idx, int key);
void d_move_node(int dir);
int d_new_radio_group(int parent, float x, float y, int selectGroup);
void d_paste(void);
void d_select_all(void);
void d_select_view(int vi);
void d_select_window(int wi);
void d_tabs_add_page(void);
char *d_unique_node_id(int win, const char *base);

/* designer_paint.c */
void d_draw_handles(int idx);
void d_draw_static_node(int idx);
void d_layout_current(void);
void d_qr_slots_free(void);
int d_tabs_item_at(int idx, float x, float y);

/* designer_canvas.c */
UiRect d_canvas_area(void);
UiRect d_code_area(void);
UiRect d_output_area(void);
void d_draw_all(void);
int d_in_canvas(float x, float y);
void d_nav_init(void);
void d_recent_nav_refresh(void);
void d_config_load(void);
void d_config_save(void);
void d_recent_add(const WCHAR *path);
void d_recent_open(int i);
int d_to_design(float sx, float sy, float *x, float *y);
void d_toolbar_activate(const DToolItem *it);

/* designer_code.c */
void d_code_init(void);
void d_code_shutdown(void);
void d_code_toggle(void);
void d_code_close(void);
void d_code_close_all(void);
void d_code_close_all_force(void);
void d_code_reload(void);
int  d_code_save(void);
int  d_code_save_all(void);
int  d_code_any_dirty(void);
int  d_code_visible(void);
int  d_code_hit(float x, float y);
int  d_code_focused(void);
int  d_output_visible(void);
int  d_output_hit(float x, float y);
int  d_output_focused(void);
UiCodeEdit *d_code_edit(void);
DCodeTab *d_code_active_tab(void);
void d_code_refresh_symbols(DCodeTab *tb, double nowMs, int force);
void d_code_jump_symbol(int ordinal);
void d_code_frame(double nowMs);
void d_code_completion_draw(void);
int  d_code_undo(int redo);
int  d_code_project_dir(WCHAR *out, int cap);
void d_code_open_path(const WCHAR *path);
void d_code_jump_action(const char *action, int propKey);
void d_code_build(int runAfter);
void d_code_build_poll(void);
void d_draw_code(void);
void d_draw_output(void);

/* designer_panels.c */
void d_symbols_blur(void);
void d_symbols_focus_list(void);
void d_symbols_focus_search(void);
int d_symbols_key(UINT vk);
int d_symbols_char(wchar_t ch);
void d_symbols_ime(void);
int d_symbols_mouse_down(float x, float y);
void d_symbols_mouse_up(void);
int d_symbols_wheel(float x, float y, float delta);
void d_draw_gen_preview(void);
void d_draw_left(void);
void d_draw_props(void);
void d_draw_status(void);
int d_validate(char *msg, int cap);

/* designer_input.c */
int d_animating(UiApp *app, void *user);
void d_blink(void);
int d_chr(wchar_t ch);
void d_ime(void);
int d_key(UINT vk);
void d_mouse_down(float x, float y);
void d_mouse_move(float x, float y);
void d_mouse_up(void);
void d_interaction_cancel(void);
float d_round4(float v);
float fabsf_local(float v);

#endif
