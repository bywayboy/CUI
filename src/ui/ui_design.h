/*
 * ui_design.h - CUI 可视化设计器运行时
 *
 * .cui 是唯一设计工程文件 (UTF-8 JSON). 模型分两层:
 *   View = 可复用根容器树; Host = Window/Dialog/Panel 外壳.
 * 生成器按"生成组"输出 C/H, 宿主引用同组视图.
 */
#ifndef CUI_UI_DESIGN_H
#define CUI_UI_DESIGN_H

#include "ui/ui_form.h"
#include "ui/ui_button_group.h"
#include "ui/ui_code_edit.h"
#include "ui/ui_color_select.h"
#include "ui/ui_context.h"
#include "ui/ui_controls.h"
#include "ui/ui_datepicker.h"
#include "ui/ui_dialog.h"
#include "ui/ui_image.h"
#include "ui/ui_ime.h"
#include "ui/ui_input.h"
#include "ui/ui_loading.h"
#include "ui/ui_md.h"
#include "ui/ui_menu.h"
#include "ui/ui_nav.h"
#include "ui/ui_pagination.h"
#include "ui/ui_popup.h"
#include "ui/ui_qrcode.h"
#include "ui/ui_ring_progress.h"
#include "ui/ui_scroll.h"
#include "ui/ui_select.h"
#include "ui/ui_tab.h"
#include "ui/ui_textarea.h"
#include "ui/ui_toast.h"
#include "ui/ui_tooltip.h"
#include "ui/ui_webview.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── 模型 ───────────────────────────────────────────────────────────── */

void UiDesign_Init(UiFormDoc *doc);
void UiDesign_Free(UiFormDoc *doc);

int UiDesign_AddGroup(UiFormDoc *doc, const char *id, const char *name);
int UiDesign_AddView(UiFormDoc *doc, const char *id, const char *name);
int UiDesign_AddHost(UiFormDoc *doc, const char *id, const char *name,
	int kind, int group);
/* 删除视图及其全部节点; 引用它的宿主 view 置 -1. */
int UiDesign_ViewRemove(UiFormDoc *doc, int view);
int UiDesign_AddNode(UiFormDoc *doc, int view, int type, int parent,
	const char *id, const char *name);
UiFormNode *UiDesign_Node(UiFormDoc *doc, int index);
UiFormView *UiDesign_View(UiFormDoc *doc, int index);
UiFormHost *UiDesign_Host(UiFormDoc *doc, int index);
UiFormGroup *UiDesign_Group(UiFormDoc *doc, int index);

void UiDesign_NodeAddChild(UiFormDoc *doc, int parent, int child);
void UiDesign_NodeDetach(UiFormDoc *doc, int index);
int  UiDesign_NodeRemove(UiFormDoc *doc, int index);
int  UiDesign_NodeMove(UiFormDoc *doc, int index, int newParent, int pos);
int  UiDesign_NodeDuplicate(UiFormDoc *doc, int index);
/* 跨文档深克隆子树到 dst 的 view/parent 末尾; ID 在目标视图内唯一化,
 * 跨文档时 Radio 解除分组. 返回新节点索引, 失败 -1. */
int  UiDesign_NodeCloneTo(const UiFormDoc *src, int index,
	UiFormDoc *dst, int view, int parent);
int  UiDesign_NodeMoveUp(UiFormDoc *doc, int index);
int  UiDesign_NodeMoveDown(UiFormDoc *doc, int index);

/* Tabs 页面: 直接子节点即页面. selected 始终是有效页索引或 -1. */
int  UiDesign_TabsPageCount(const UiFormDoc *doc, int tabs);
int  UiDesign_TabsPageAt(const UiFormDoc *doc, int tabs, int page);
int  UiDesign_TabsSelectedPage(const UiFormDoc *doc, int tabs);
int  UiDesign_TabsSetSelectedPage(UiFormDoc *doc, int tabs, int page);
int  UiDesign_TabsInsertPage(UiFormDoc *doc, int tabs, int pos,
	const char *id, const char *name);
int  UiDesign_TabsRemovePage(UiFormDoc *doc, int tabs, int page);
int  UiDesign_TabsMovePage(UiFormDoc *doc, int tabs, int from, int to);
void UiDesign_TabsNormalize(UiFormDoc *doc, int tabs);
/* Tabs 转场配置: tabAnimAxis 0 = 即时切换 (旧工程默认). */
int  UiDesign_TabAnimEnabled(const UiFormNode *n);
void UiDesign_TabAnimConfig(const UiFormNode *n, UiTabPagerConfig *cfg);

int UiDesign_FindNode(const UiFormDoc *doc, int view, const char *id);
int UiDesign_FindView(const UiFormDoc *doc, const char *id);
int UiDesign_FindHost(const UiFormDoc *doc, const char *id);
int UiDesign_FindGroup(const UiFormDoc *doc, const char *id);

/* RadioGroup 元数据: 独立于节点树. */
int UiDesign_RadioGroupAdd(UiFormDoc *doc, int view,
	const char *id, const char *name);
int UiDesign_RadioGroupRemove(UiFormDoc *doc, int group);
UiFormRadioGroup *UiDesign_RadioGroup(UiFormDoc *doc, int group);
int UiDesign_RadioGroupFind(const UiFormDoc *doc, unsigned uid);
int UiDesign_RadioGroupForNode(const UiFormDoc *doc, int node);
int UiDesign_RadioGroupAssign(UiFormDoc *doc, int node, int group);
int UiDesign_RadioGroupNormalize(UiFormDoc *doc, int group);
int UiDesign_RadioGroupSelectedNode(const UiFormDoc *doc, int group);
int UiDesign_RadioGroupSetSelectedNode(UiFormDoc *doc, int group, int node);
/* 按视图树的先序返回组成员; ordinal 为 0..count-1. */
int UiDesign_RadioGroupMemberCount(const UiFormDoc *doc, int group);
int UiDesign_RadioGroupMemberAt(const UiFormDoc *doc, int group, int ordinal);

int  UiDesign_SetString(char **dst, const char *src);
void UiDesign_SetText(char *dst, int cap, const char *src);
int  UiDesign_NodeSetText(UiFormNode *n, const char *text);
int  UiDesign_NodeSetHint(UiFormNode *n, const char *hint);
int  UiDesign_NodeSetOptions(UiFormNode *n, const char *options);

int  UiDesign_OptionCount(const char *options);
int  UiDesign_OptionsUpdate(UiFormOptions *opt, const char *options);
void UiDesign_OptionsFree(UiFormOptions *opt);

/* 新建默认工程 */
int  UiDesign_DefaultDoc(UiFormDoc *doc);

/* ── JSON / 文件 ────────────────────────────────────────────────────── */

char *UiDesign_ToJson(const UiFormDoc *doc); /* HeapAlloc; caller frees */
int  UiDesign_FromJson(UiFormDoc *doc, const char *text);
int  UiDesign_LoadFile(UiFormDoc *doc, const wchar_t *path);
int  UiDesign_SaveFile(UiFormDoc *doc, const wchar_t *path);

/* ── 运行时 ─────────────────────────────────────────────────────────── */

/* 节点事件回调: 初始化时按节点绑定, 触发时直接调用函数指针 (不比较字符串).
 * nodeId = 触发节点的 ID; user = 绑定时传入的上下文. */
typedef void (*UiDesignEventFn)(void *user, const char *nodeId);

typedef struct UiDesignNodeState {
	int inited;
	UiDesignEventFn clickFn;
	void *clickUser;
	UiDesignEventFn changeFn;
	void *changeUser;
	UiInput input;
	UiCheckbox checkbox;
	UiSwitch sw;
	UiSlider slider;
	UiSelect select;
	int radioSlot;        /* 组内可见项下标, -1 = 无 */
	UiTextArea ta;
	UiDatePicker dp;
	UiColorSelect cs;
	UiQrCode qr;
	UiRingProgress ring;
	UiTabBar bar;
	UiTabPager tabPager;
	int barCount;
	const char **tabLabels;
	int tabLabelCap;
	wchar_t *taHint;      /* TextArea placeholder 由控件保存指针, 需自持 */
	wchar_t *inputHint;   /* UiInput 同样保存 hint 指针 */
	char *text;
	UiFormOptions options;
	UiImage *image;
	char *srcCache;       /* 已加载的 src, 变化时重载 */
	UiScrollView scroll;
	float scrollContentH;
	UiMenu menu;
	UiMenuItem *menuItems;
	int menuItemCap;
	UiNavBar nav;
	UiNavItem *navItems;
	int navItemCap;
	UiButtonGroup bgroup;
	UiPagination pager;
	UiLoading loading;
	UiCodeEdit ce;
	void *md;             /* UiMarkdown*, 仅链接 ui_design_heavy 时真实 */
	void *web;            /* UiWebView*, 同上 */
} UiDesignNodeState;

/* 每个 RadioGroup 的运行时状态, 下标与 doc->radioGroups 对齐. */
typedef struct UiDesignRadioGroupState {
	UiRadioGroup radio;
	UiRadio *items;
	int itemCap;
	UiDesignEventFn changeFn;
	void *changeUser;
} UiDesignRadioGroupState;

typedef struct UiDesignInstance {
	UiFormDoc *doc;
	int host;           /* host index */
	int view;           /* 挂载视图, -1 = 空 */
	UiContext *ui;
	UiPopupManager *pm;
	UiIme *ime;
	UiRect *rects;
	UiDesignNodeState *states;
	int stateCount;
	UiDesignRadioGroupState *radioStates;
	int radioStateCount;
	UiDialog dialog;
	int dialogReady;
	UiToast toast;
	int toastReady;
	UiTooltip tip;
	wchar_t *resDir;      /* 本地资源解析目录 (exe 目录或 .cui 目录) */
	int hoverNode;
	UiId hoverId;         /* MouseMove 时的命中 id (Tooltip target) */
	int pressNode;        /* MouseDown 命中的节点, MouseUp 同点触发 click */
	double lastNow;       /* Scroll Tick 的 dt 来源 */
	UiRect lastRc;        /* 最近一次 Draw 的视图矩形 (Toast/Tooltip 尺寸) */
} UiDesignInstance;

int  UiDesignInstance_Init(UiDesignInstance *inst, UiFormDoc *doc,
	int host, UiContext *ui, UiPopupManager *pm, UiIme *ime);
void UiDesignInstance_Shutdown(UiDesignInstance *inst);
/* 按节点 ID 绑定 click/change, 初始化阶段调用; 节点不存在返回 0.
 * 同一节点同类事件后绑定的覆盖先前的; 未绑定的节点触发时不做任何事. */
int UiDesign_BindClick(UiDesignInstance *inst, const char *nodeId,
	UiDesignEventFn fn, void *user);
int UiDesign_BindChange(UiDesignInstance *inst, const char *nodeId,
	UiDesignEventFn fn, void *user);
/* RadioGroup 的组级 onChange, 按组 ID 绑定. */
int UiDesign_BindRadioChange(UiDesignInstance *inst, const char *groupId,
	UiDesignEventFn fn, void *user);
const char *UiDesign_GetText(UiDesignInstance *inst, const char *nodeId);
void UiDesign_SetTextValue(UiDesignInstance *inst, const char *nodeId,
	const char *text);
/* 统一值/状态 API: 同时写模型与控件状态; 节点不存在或类型不适用返回 0.
 * value: Slider/Progress/Ring/Pagination(页); checked: Checkbox/Switch;
 * selected: Select/Tabs/ButtonGroup/NavBar. */
int   UiDesign_SetValue(UiDesignInstance *inst, const char *nodeId, float v);
float UiDesign_GetValue(UiDesignInstance *inst, const char *nodeId);
int   UiDesign_SetChecked(UiDesignInstance *inst, const char *nodeId, int on);
int   UiDesign_GetChecked(UiDesignInstance *inst, const char *nodeId);
int   UiDesign_SetSelected(UiDesignInstance *inst, const char *nodeId, int index);
int   UiDesign_GetSelected(UiDesignInstance *inst, const char *nodeId);
int   UiDesign_SetVisible(UiDesignInstance *inst, const char *nodeId, int on);
int   UiDesign_SetEnabled(UiDesignInstance *inst, const char *nodeId, int on);
/* 宿主级 Toast (全窗 overlay, 非节点). kind: UiToastKind. */
void  UiDesign_Toast(UiDesignInstance *inst, const char *text, int kind);
/* 本地图片/QR logo 的解析目录; NULL = 进程当前目录. */
void  UiDesign_SetResourceDir(UiDesignInstance *inst, const wchar_t *dir);
/* 可选重型组件 (Markdown/WebView2): 链接 ui_design_heavy.obj (+OPT_OBJS/
 * WEBVIEW_OBJS) 后在 init 调用一次, 运行时才创建真实控件; 未链接时占位绘制.
 * 不含这两类节点的工程无需链接, 保持体积. */
void  UiDesign_AttachHeavy(void);
int   UiDesign_Wheel(UiDesignInstance *inst, float x, float y, float delta);
/* 宿主原始消息钩子 (UiApp cb.input): 转发 WebView 等需要原始消息的控件. */
int   UiDesign_Input(UiDesignInstance *inst, UINT msg, WPARAM wp, LPARAM lp);
void UiDesign_Draw(UiDesignInstance *inst, UiRect rc);
/* 窗口宿主入口: 先按主题画窗口背景与边框, 再画视图.
 * 生成代码的 <host>_Draw 与设计器预览共用, 保证空容器窗口不透明. */
void UiDesign_DrawWindow(UiDesignInstance *inst, UiRect rc);
void UiDesign_DrawOverlay(UiDesignInstance *inst);
/* Gfx_End 之后调用: 同步 ColorSelect 的合成器交互层. 使用颜色控件的
 * 宿主必须每帧调用 (设计器/生成代码的宿主跳过后颜色条不刷新). */
void UiDesign_EndFrame(UiDesignInstance *inst);
int  UiDesign_DialogIsOpen(const UiDesignInstance *inst);
int  UiDesign_DialogOpen(UiDesignInstance *inst, UiId owner);
void UiDesign_DialogDraw(UiDesignInstance *inst);
void UiDesign_MouseDown(UiDesignInstance *inst, float x, float y);
void UiDesign_MouseMove(UiDesignInstance *inst, float x, float y);
void UiDesign_MouseUp(UiDesignInstance *inst);
int  UiDesign_Key(UiDesignInstance *inst, UINT vk);
int  UiDesign_Char(UiDesignInstance *inst, wchar_t ch);
void UiDesign_OnIme(UiDesignInstance *inst);
void UiDesign_Blink(UiDesignInstance *inst);
int  UiDesign_Busy(const UiDesignInstance *inst);

/* ── 代码生成 ───────────────────────────────────────────────────────── */

/* 生成一个组; dir 是 .cui 所在目录. 返回写入文件数, -1 = 失败.
 * report 返回错误/摘要文本. */
int UiDesign_GenerateGroup(const UiFormDoc *doc, int group,
	const wchar_t *dir, char *report, int cap);
/* 单个宿主导出: 输出 <宿主ID>.ui.c/.h, 与生成组互不影响. */
int UiDesign_GenerateHost(const UiFormDoc *doc, int host,
	const wchar_t *dir, char *report, int cap);
int UiDesign_GenerateAll(const UiFormDoc *doc, const wchar_t *dir,
	char *report, int cap);

/* 生成预览: 不写文件, 报告每个输出文件的状态.
 * status: 0 = 新增, 1 = 内容有变化, 2 = 无变化. 返回文件总数, -1 = 失败. */
typedef struct UiDesignGenFile {
	char *name;
	int status;
	int oldLines;
	int newLines;
	int added;
	int removed;
} UiDesignGenFile;

int UiDesign_PreviewAll(const UiFormDoc *doc, const wchar_t *dir,
	UiDesignGenFile *files, int maxFiles, char *report, int cap);
void UiDesign_GenFilesFree(UiDesignGenFile *files, int count);

/* 由组/宿主 id 生成合法 C 标识/枚举名. */
const char *UiDesign_Symbol(const char *id, char *out, int cap);
char *UiDesign_SymbolAlloc(const char *id);

#ifdef __cplusplus
}
#endif

#endif /* CUI_UI_DESIGN_H */
