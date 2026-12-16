/*
 * ui_anim.h - 轻量动画内核: 按控件 ID 存"通道"标量, 两种运动模型
 *
 *   1) 指数平滑 (SMOOTH): 交互态 (hover/press/focus/glow), 天然可中途反向
 *      v += (target - v) * dt / (tau + dt)      —— 不用 exp(), 帧率无关
 *   2) 显式补间 (TWEEN): 转场 (淡入/上滑), from -> to 在固定时长内按缓动走完
 *
 * 约定:
 *   - 只在 UI 线程访问; 池按需增长, Ui_ContextShutdown 释放;
 *   - 时间由 Ui_AnimAdvance(dt) 推进 (QPC 得来的毫秒);
 *   - 控件不持有动画状态, 只按 UiId + 通道读取;
 *   - "显示动画"关闭时 (reduced=1) 所有通道立即到位.
 */
#ifndef SCV2_UI_ANIM_H
#define SCV2_UI_ANIM_H

#include "ui/ui_types.h"

typedef struct UiContext UiContext;

/* 语义通道: 内置控件共用; 8 以后留给控件自定义 (进度条/自绘等) */
enum {
	UI_AN_HOVER = 0,
	UI_AN_PRESS,
	UI_AN_FOCUS,
	UI_AN_GLOW,
	UI_AN_ALPHA,      /* 0..1 透明度 (转场/淡入) */
	UI_AN_OFFSET,     /* DIP 位移 (状态文字上滑) */
	UI_AN_PROGRESS,   /* 0..1 进度 */
	UI_AN_USER = 8,
	UI_AN_CH = 16
};

#define UI_AN_INITIAL_ENTRIES 64

enum { UI_AN_IDLE = 0, UI_AN_SMOOTH, UI_AN_TWEEN };
enum { UI_AN_EASE_LINEAR = 0, UI_AN_EASE_OUT, UI_AN_EASE_INOUT };

typedef struct {
	float    cur, target;   /* SMOOTH */
	float    from, to;      /* TWEEN */
	uint32_t t0, dur;       /* TWEEN: 起点 ms / 时长 ms */
	uint8_t  mode, ease;
	uint8_t  inited;        /* 有控件写过这个通道? 没写过时 Get 返回默认值 */
} UiAnimChan;

typedef struct {
	UiId       id;
	UiAnimChan ch[UI_AN_CH];
	UiRect     rect;        /* 最近一次绘制位置 (DIP), 动画帧脏区用 */
	uint32_t   seen;        /* 最近一次被访问的帧号 (GC 用) */
	uint8_t    used;
	uint8_t    hasRect;
} UiAnimEntry;

void  Ui_AnimSetReduced(UiContext *ctx, int reduced);

/* 直接设值 (无动画); 用于初始化或重置 */
void  Ui_AnimSet(UiContext *ctx, UiId id, int ch, float v);

/* 平滑到 target (tau 由通道默认值决定) */
void  Ui_AnimSmooth(UiContext *ctx, UiId id, int ch, float target);

/* 通道的指数平滑时间常数 (ms). 合成器路径与 CPU 降级共用同一套节奏参数. */
float Ui_AnimChanTauMs(int ch);

/* 合成器覆盖层过渡时长: 3τ 是指数平滑的视觉收敛时间 (≈95%),
 * 与 CPU 通道保持同速; 曲线在 gfx 侧用 EASE_OUT (1-(1-p)^3) 对齐. */
int   Ui_AnimFxMs(int ch);

/* 转场 (非状态通道) 的共用时长: 弹层/内容切换/箭头旋转.
 * 合成器 FX 与 CPU 降级都从这里取, 两边不能各写一个数字. */
enum {
	UI_AN_TWEEN_PANEL = 0,   /* 弹层/菜单/下拉 打开 */
	UI_AN_TWEEN_PANEL_OUT,   /* 弹层离场 (收起) */
	UI_AN_TWEEN_CONTENT,     /* 面板内内容切换 (日期月份) */
	UI_AN_TWEEN_ARROW        /* 下拉箭头旋转 */
};
int   Ui_AnimTweenMs(int kind);

/* 从当前值补间到 target; ease 见 UI_AN_EASE_* */
void  Ui_AnimTo(UiContext *ctx, UiId id, int ch, float target, int ms, int ease);

/* 同 Ui_AnimTo, 但幂等: 目标未变时 (补间进行中/已到位) 不重启,
 * 供控件每帧声明"应处于哪个状态"使用。 */
void  Ui_AnimTweenTo(UiContext *ctx, UiId id, int ch, float target, int ms,
	int ease);

/* 读当前值; 条目不存在时返回 def (并建立初始值) */
float Ui_AnimGet(UiContext *ctx, UiId id, int ch, float def);

/* 每帧推进一次 (dtMs 会被夹到 0..100) */
void  Ui_AnimAdvance(UiContext *ctx, float dtMs);

/* 记录控件绘制矩形 (每帧绘制时调用, 供动画帧局部失效) */
void  Ui_AnimSetRect(UiContext *ctx, UiId id, UiRect rc);

/* 取走"本帧动画改动的区域": 0=无变化, 1=out 有矩形, 2=需整窗 (如窗口淡入) */
int   Ui_AnimTakeDirty(UiContext *ctx, UiRect *out);
/* 组件逐帧自绘 (如 loading 动画) 时登记脏区; 由动画循环统一失效, 避免在
 * WM_PAINT 内 InvalidateRect 造成消息循环无法排空。 */
void  Ui_AnimDirtyRect(UiContext *ctx, UiRect r);

/* 还有通道在动? (驱动帧时钟) */
int   Ui_AnimBusy(UiContext *ctx);

#endif /* SCV2_UI_ANIM_H */
