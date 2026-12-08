/*
 * ui_form.h - 中性表单内核: schema + 布局求解 + 类型元数据
 *
 * 编辑器与编译式生成代码共享这一层. 生成应用只链接 ui_form_layout.obj
 * (及控件/gfx), 不依赖编辑、运行时、JSON 或代码生成层.
 *
 * UiFormDoc 有两种所有权模式:
 *   动态文档 - 堆分配, 由文档所有者 Init/Free;
 *   生成代码 - 静态数组 + 字面量初始化, 永不 Free, 内核只读.
 * 影响布局/命中的活字段 (selected/visible/enabled/value) 由类型化 setter
 * 直接写静态表条目; 控件交互态在控件 static 里.
 */
#ifndef CUI_UI_FORM_H
#define CUI_UI_FORM_H

#include "ui/ui_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	UI_FN_ABSOLUTE = 0,
	UI_FN_COLUMN,
	UI_FN_ROW,
	UI_FN_GRID,
	UI_FN_PANEL,
	UI_FN_LABEL,
	UI_FN_BUTTON,
	UI_FN_INPUT,
	UI_FN_CHECKBOX,
	UI_FN_SWITCH,
	UI_FN_SLIDER,
	UI_FN_PROGRESS,
	UI_FN_SELECT,
	UI_FN_IMAGE,
	UI_FN_SEPARATOR,
	UI_FN_TABS,        /* 容器: 子节点即页, 页签文字取子节点名称 */
	UI_FN_TEXTAREA,
	UI_FN_DATEPICKER,
	UI_FN_COLORSEL,
	UI_FN_QRCODE,
	UI_FN_RINGPROGRESS,
	UI_FN_RADIO,
	UI_FN_SCROLL,       /* 容器: 子节点按列排布, 内容超出视口可滚动 */
	UI_FN_MENU,         /* 菜单按钮: 点击弹出 UiMenu, 项来自 options */
	UI_FN_NAVBAR,       /* 行内导航条, 项来自 options */
	UI_FN_BUTTONGROUP,  /* 按钮组, 项来自 options */
	UI_FN_PAGINATION,   /* 分页条 */
	UI_FN_LOADING,      /* 父容器级遮罩, visible 控制显示 */
	UI_FN_CODEEDIT,     /* 代码编辑器 */
	UI_FN_MARKDOWN,     /* Markdown 渲染 (自带滚动) */
	UI_FN_WEBVIEW,      /* WebView2 托管 (设计态占位) */
	UI_FN_COUNT
} UiFormType;

enum {
	UI_FN_SIZE_FIXED = 0,
	UI_FN_SIZE_AUTO,
	UI_FN_SIZE_FILL,
	UI_FN_SIZE_GROW
};

enum {
	UI_FN_ALIGN_START = 0,
	UI_FN_ALIGN_CENTER,
	UI_FN_ALIGN_END
};

enum {
	UI_FN_VALIGN_TOP = 0,
	UI_FN_VALIGN_CENTER,   /* 默认: 与旧文档一致 */
	UI_FN_VALIGN_BOTTOM
};

enum {
	UI_FN_ANCHOR_LEFT = 1u << 0,
	UI_FN_ANCHOR_TOP = 1u << 1,
	UI_FN_ANCHOR_RIGHT = 1u << 2,
	UI_FN_ANCHOR_BOTTOM = 1u << 3
};

typedef struct UiFormNode {
	int type;
	int owner;          /* window index */
	int parent;         /* -1 = 根 */
	int *children;
	int childCount, childCap;
	int visible, locked;

	char *id;
	char *name;

	/* 通用尺寸/布局 */
	int wMode, hMode;
	float w, h, minW, minH, maxW, maxH;
	float grow;
	int align;          /* 布局交叉轴对齐: UI_FN_ALIGN_* */
	int textAlign;      /* 单行文本水平对齐: UI_FN_ALIGN_* */
	int textVAlign;     /* 单行文本垂直对齐: UI_FN_VALIGN_* */
	float margin[4];    /* 左/上/右/下 */
	float padding[4];
	float gap;
	float radius;       /* Panel 圆角, DIP */

	/* Absolute */
	float x, y;
	unsigned anchors;

	/* Grid */
	int gridRows, gridCols;
	float gridRowGap, gridColGap;
	int gridRow, gridCol, rowSpan, colSpan;
	/* 列宽轨道: "120,1fr,auto" (px / fr 权重 / auto=列内子项设计宽);
	 * 空 = 均分. 列数由 gridCols 决定 (0 = 取轨道数). */
	char *gridColTracks;

	/* 数据 */
	char *text;
	char *hint;
	char *options;        /* 节点持有; UTF-8 逗号分隔 */
	float value;
	int checked, enabled, selected, variant;
	unsigned radioGroupUid; /* 0 = 未分组; 仅 Radio 使用 */
	int mode;           /* DatePicker: UiDatePickerMode */
	int readonly;       /* TextArea */
	unsigned color;     /* ColorSelect / QR 前景色: 0xAARRGGBB */
	unsigned bgColor;   /* QR 背景色: 0xAARRGGBB */
	int ecc;            /* QR 纠错等级: UiQrEcc */
	char *logoSrc;      /* QR 中央 Logo 图片路径 (UTF-8) */
	float logoRatio;    /* QR Logo 边长 / 码区边长 */
	float qrPad;        /* QR 绘制区域到组件四边留白 (模块) */
	char *src;          /* Image 路径/URL; WebView URL (UTF-8) */
	char *tip;          /* 悬停提示 (全类型, UTF-8) */
	float valueMin, valueMax; /* Slider/Progress 数值范围, 默认 0/1 */
	int pageTotal, pageSize;  /* Pagination: 总条数 / 每页条数 */
	int fit;            /* Image: UiImageFit */
	int syntax;         /* CodeEdit: 0=off 1=C/C++ */
	float ringMax;      /* RingProgress 数值范围上限 */
	float ringWidth;    /* RingProgress 环宽 (DIP) */
	/* Tabs 页面转场: axis 0=关闭, 1=横向, 2=纵向 (UI_TAB_AXIS_*) */
	int tabAnimAxis;
	int tabAnimFade;
	int tabAnimReverse;
	float tabAnimMs;
	char *onClick;
	char *onChange;
} UiFormNode;

typedef enum {
	UI_FH_WINDOW = 0,   /* 独立窗口 */
	UI_FH_DIALOG,       /* 虚拟 Dialog 覆盖层 */
	UI_FH_PANEL         /* 供应用嵌入的内容块 */
} UiFormHostKind;

/* 视图: 可复用的根容器树, 不含宿主外壳. */
typedef struct UiFormView {
	char *id;
	char *name;
	float w, h;         /* 设计尺寸 (宿主可覆盖) */
	int group;          /* group index, -1 = 不生成 */
	int root;           /* node index, -1 = 无 */
} UiFormView;

/* 宿主: 窗口/Dialog/Panel 外壳, 挂载一个视图. */
typedef struct UiFormHost {
	char *id;
	char *name;
	char *title;
	int kind;           /* UiFormHostKind */
	int group;          /* group index, -1 = 不生成 */
	float w, h, minW, minH;
	int theme;          /* UiThemeId */
	int view;           /* view index, -1 = 无内容 */
} UiFormHost;

typedef struct UiFormGroup {
	char *id;
	char *name;
	char *outputC;
	char *outputH;
	char *symbolPrefix;
} UiFormGroup;

/* RadioGroup 是元数据, 不是布局节点. Radio 用 groupUid 归属. */
typedef struct UiFormRadioGroup {
	unsigned uid;
	int owner;            /* view index */
	char *id;
	char *name;
	char *selectedRadioId; /* 稳定 Radio 节点 ID */
	char *onChange;
	int enabled;
} UiFormRadioGroup;

typedef struct UiFormDoc {
	UiFormGroup *groups;
	int groupCount, groupCap;
	UiFormRadioGroup *radioGroups;
	int radioGroupCount, radioGroupCap;
	unsigned nextRadioGroupUid;
	UiFormView *views;
	int viewCount, viewCap;
	UiFormHost *hosts;
	int hostCount, hostCap;
	UiFormNode *nodes;
	int nodeCount, nodeCap;
	char *name;
	char *path;           /* 最近打开/保存的 .cui, UTF-8 */
	int dirty;
} UiFormDoc;

typedef struct UiFormOptions {
	char *cache;
	char *storage;
	const char **items;
	int count;
	int itemCap;
} UiFormOptions;

/* ── 类型元数据 (纯查询) ────────────────────────────────────────────── */

const char *UiForm_TypeName(int type);
float UiForm_DefaultW(int type);
float UiForm_DefaultH(int type);
int  UiForm_IsContainer(int type);
int  UiForm_IsLayoutContainer(int type);
int  UiForm_CanParent(int parentType, int childType);
int  UiForm_LayoutParent(const UiFormDoc *doc, int index);
int  UiForm_TypeFromName(const char *name);
/* 把旧的 AUTO/GROW 尺寸模式归一化为 FIXED/FILL. */
void UiForm_NormalizeSizeModes(UiFormDoc *doc);

/* ── 布局求解 / 命中 (纯计算, rects 长度 >= doc->nodeCount) ─────────── */

int UiForm_Layout(const UiFormDoc *doc, int view, UiRect client,
	UiRect *rects, int rectCap);
int UiForm_FindNodeAt(const UiFormDoc *doc, int view,
	const UiRect *rects, float x, float y);
/* 解析/求解 Grid 列轨道并输出每列绝对位置. xs/ws 按目标列数分配;
 * 返回实际列数 (>=1). 规格空或无效时各列 1fr 均分; AUTO 取列内子项设计宽. */
int UiForm_GridColumns(const UiFormDoc *doc, const UiFormNode *n,
	UiRect inner, float *xs, float *ws, int cap);
/* Scroll 内容高度: 子节点按列排布的自然高之和 + gap + padding. */
float UiForm_ScrollContentH(const UiFormDoc *doc, int node);

/* 布局内部 helper (运行时/绘制共享) */
float dn_clampf(float v, float lo, float hi);
float dn_tabs_header_h(int variant);
void dn_inset(UiRect r, const float *pad, UiRect *out);

#ifdef __cplusplus
}
#endif

#endif