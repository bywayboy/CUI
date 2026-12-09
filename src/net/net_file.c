/*
 * net_file.c - 文件读取与变化监控 (IOCP)
 *
 * 机制: ReadDirectoryChangesW 监控父目录 (Windows 唯一可用的文件监控原语) +
 *       IOCP 完成包; 通知只当脏标记, 真实状态由对账 (打开同名文件, 比对
 *       volume serial + file index + 大小) 决定。删除/改名重建时先把旧文件
 *       尾巴读完再切换, 用户只看到 changed(REPLACED), 无需重开。
 *
 * 设计文档: docs/CUI-文件监控-设计方案.md
 */
#include "net/net_internal.h"
#include "log.h"

void *malloc(size_t sz);
void *calloc(size_t n, size_t sz);
void free(void *p);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
size_t strlen(const char *s);

#define FILE_CHUNK_DEF    65536
#define FILE_CHUNK_MIN    4096
#define FILE_CHUNK_MAX    (1024 * 1024)
#define FILE_NOTIFY_CAP   65536
#define FILE_READ_FAIL_MAX 4        /* 连续同步失败后放弃该句柄 */

#define FILE_ST_NOTIFY_ENUM_DIR 0xC000010DU  /* STATUS_NOTIFY_ENUM_DIR */

/* ── 命令载荷 ───────────────────────────────────────────────────────── */

typedef struct NetFileCmd {
	WCHAR *path;        /* OPEN: UTF-16 路径 (归本结构) */
	int fromEnd;
	int watch;
	int chunk;
	int lifecycle;
	uint64_t offset;    /* SEEK */
	int maxBytes;       /* READ */
	int enable;         /* WATCH */
} NetFileCmd;

/* ── 事件载荷 ───────────────────────────────────────────────────────── */

typedef struct NetFileMsg {
	uint64_t offset;
	int len;
	char data[1];
} NetFileMsg;

typedef struct NetFileChange {
	uint64_t size;
	int flags;          /* UI_FILE_F_*; ERROR 时 1=致命 */
} NetFileChange;

/* ── IO 侧状态 ──────────────────────────────────────────────────────── */

struct NetFile {
	uint64_t id;
	NetIo *io;
	HANDLE h;
	WCHAR *path;        /* 规范化绝对路径 */
	WCHAR *dir;         /* 父目录 (含末尾分隔符) */
	WCHAR *name;        /* 指向 path 内文件名部分 */
	uint64_t size;
	uint64_t readPos;
	int chunk;
	int lifecycle;
	int watch;
	int reading;
	int gone;
	int dead;
	int readFails;
	/* 延迟切换 (删除/改名重建) */
	int replacing;
	HANDLE newH;
	uint64_t newSize;
	DWORD newVol;
	ULONGLONG newIdx;
	/* 读取泵 */
	int pullMode;       /* 0=空闲 1=拉模式有界 2=监控自动 */
	int pullLeft;
	int pullGot;
	DWORD vol;
	ULONGLONG idx;
	int gen;            /* Seek 后丢弃在途包 */
	NetFileWatch *w;
	NetFile *next;
};

struct NetFileWatch {
	NetIo *io;
	HANDLE h;
	WCHAR *dir;
	int refs;
	int dead;
	int arming;
	NetOp *op;
	NetFileWatch *next;
};

/* ── 字符串 / 路径 ──────────────────────────────────────────────────── */

static WCHAR *f_widen_(const char *s)
{
	int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
	WCHAR *w;
	if (n > 0) {
		w = (WCHAR *)malloc(sizeof(WCHAR) * (size_t)n);
		if (w) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
		return w;
	}
	/* 非法 UTF-8: 退回系统 ANSI 代码页, 兼容 GBK 路径 */
	n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
	if (n <= 0) return NULL;
	w = (WCHAR *)malloc(sizeof(WCHAR) * (size_t)n);
	if (w) MultiByteToWideChar(CP_ACP, 0, s, -1, w, n);
	return w;
}

static WCHAR *f_dupw_(const WCHAR *s)
{
	size_t n, i;
	WCHAR *d;
	if (!s) return NULL;
	for (n = 0; s[n]; n++) {}
	n++;
	d = (WCHAR *)malloc(n * sizeof(WCHAR));
	if (d) { for (i = 0; i < n; i++) d[i] = s[i]; }
	return d;
}

static WCHAR *f_fullpath_(const WCHAR *p)
{
	DWORD n = GetFullPathNameW(p, 0, NULL, NULL);
	WCHAR *buf;
	if (n == 0) return NULL;
	buf = (WCHAR *)malloc(sizeof(WCHAR) * (size_t)(n + 1));
	if (!buf) return NULL;
	if (GetFullPathNameW(p, n + 1, buf, NULL) == 0) { free(buf); return NULL; }
	return buf;
}

/* 父目录: 复制到最后一个分隔符 (含)。CreateFileW 接受末尾反斜杠。 */
static WCHAR *f_dirname_(const WCHAR *path)
{
	const WCHAR *last = NULL, *p;
	size_t n;
	WCHAR *d;

	for (p = path; *p; p++)
		if (*p == L'\\' || *p == L'/') last = p;
	if (!last) return NULL;
	n = (size_t)(last - path) + 1;
	d = (WCHAR *)malloc(sizeof(WCHAR) * (n + 1));
	if (!d) return NULL;
	memcpy(d, path, sizeof(WCHAR) * n);
	d[n] = 0;
	return d;
}

static WCHAR *f_basename_(WCHAR *path)
{
	WCHAR *last = NULL, *p;
	for (p = path; *p; p++)
		if (*p == L'\\' || *p == L'/') last = p;
	return last ? last + 1 : path;
}

static WCHAR f_lowerw_(WCHAR c)
{
	if (c >= L'A' && c <= L'Z') return (WCHAR)(c - L'A' + L'a');
	return c;
}

/* 通知名 (无结尾 0) 与 f->name 比较; ASCII 大小写不敏感 */
static int f_name_eq_(const WCHAR *n, int nlen, const WCHAR *name)
{
	int i;
	for (i = 0; i < nlen; i++) {
		if (name[i] == 0) return 0;
		if (f_lowerw_(n[i]) != f_lowerw_(name[i])) return 0;
	}
	return name[nlen] == 0;
}

static int f_dir_eq_(const WCHAR *a, const WCHAR *b)
{
	if (!a || !b) return 0;
	while (*a && *b) {
		if (f_lowerw_(*a) != f_lowerw_(*b)) return 0;
		a++; b++;
	}
	return *a == 0 && *b == 0;
}

/* ── 事件 ───────────────────────────────────────────────────────────── */

static NetEv *f_ev_new_(NetFile *f, int type)
{
	return net_ev_new(f->io->owner, type, f->id);
}

static void f_emit_change_(NetFile *f, int type, int flags, uint64_t size)
{
	NetEv *ev = f_ev_new_(f, type);
	NetFileChange *c;
	if (!ev) return;
	c = (NetFileChange *)calloc(1, sizeof(NetFileChange));
	if (!c) { net_ev_free(ev); return; }
	c->size = size;
	c->flags = flags;
	ev->p = c;
	net_post(f->io, ev);
}

static void f_emit_data_(NetFile *f, const char *buf, int len, uint64_t off)
{
	NetEv *ev = f_ev_new_(f, NET_EV_FILE_DATA);
	NetFileMsg *m;
	if (!ev) return;
	m = (NetFileMsg *)calloc(1, sizeof(NetFileMsg) + (size_t)(len > 0 ? len : 1));
	if (!m) { net_ev_free(ev); return; }
	m->offset = off;
	m->len = len;
	if (len > 0) memcpy(m->data, buf, (size_t)len);
	ev->p = m;
	f->io->bytesIn += (uint64_t)(len > 0 ? len : 0);
	net_post(f->io, ev);
}

/* id 可能还没有 NetFile (打开失败) */
static void f_emit_error_id_(NetIo *io, uint64_t id, int err, const char *msg,
	int fatal)
{
	NetEv *ev = net_ev_new(io->owner, NET_EV_FILE_ERROR, id);
	NetFileChange *c;
	if (!ev) return;
	c = (NetFileChange *)calloc(1, sizeof(NetFileChange));
	if (!c) { net_ev_free(ev); return; }
	c->flags = fatal ? 1 : 0;
	ev->p = c;
	ev->code = err;
	Net_StrCopy(ev->reason, (int)sizeof(ev->reason), msg ? msg : "");
	net_post(io, ev);
}

static void f_emit_error_(NetFile *f, int err, const char *msg)
{
	f_emit_error_id_(f->io, f->id, err, msg, 0);
}

/* ── 释放 ───────────────────────────────────────────────────────────── */

static void f_watch_destroy_(NetFileWatch *w);

static void f_watch_free_(NetFileWatch *w)
{
	NetFileWatch **pp;
	if (!w) return;
	for (pp = &w->io->watches; *pp; pp = &(*pp)->next) {
		if (*pp == w) { *pp = w->next; break; }
	}
	if (w->h != INVALID_HANDLE_VALUE) CloseHandle(w->h);
	if (w->op) {
		free(w->op->buf);
		free(w->op);
	}
	if (w->dir) free(w->dir);
	free(w);
}

/* 有在途通知包时延迟到完成回调再释放; 否则立即释放 */
static void f_watch_destroy_(NetFileWatch *w)
{
	if (!w || w->dead) return;
	w->dead = 1;
	if (w->h != INVALID_HANDLE_VALUE) {
		CancelIoEx(w->h, NULL);
		CloseHandle(w->h);
		w->h = INVALID_HANDLE_VALUE;
	}
	if (!w->arming) f_watch_free_(w);
}

static void f_free_(NetFile *f)
{
	NetFile **pp;
	if (!f) return;
	if (f->w) {
		NetFileWatch *w = f->w;
		f->w = NULL;
		if (--w->refs <= 0) f_watch_destroy_(w);
	}
	if (f->h != INVALID_HANDLE_VALUE) { CloseHandle(f->h); f->h = INVALID_HANDLE_VALUE; }
	if (f->newH != INVALID_HANDLE_VALUE) {
		CloseHandle(f->newH);
		f->newH = INVALID_HANDLE_VALUE;
	}
	for (pp = &f->io->files; *pp; pp = &(*pp)->next) {
		if (*pp == f) { *pp = f->next; break; }
	}
	if (f->path) free(f->path);
	if (f->dir) free(f->dir);
	free(f);
}

static NetFile *f_by_id_(NetIo *io, uint64_t id)
{
	NetFile *f;
	for (f = io->files; f; f = f->next)
		if (f->id == id) return f;
	return NULL;
}

/* ── 读取泵 ─────────────────────────────────────────────────────────── */

static void f_pump_(NetFile *f);
static void f_reconcile_(NetFile *f, int resync);

static void f_pump_done_(NetFile *f)
{
	if (f->pullMode == 1 && f->pullGot == 0)
		f_emit_data_(f, NULL, 0, f->readPos);   /* 拉模式: 已到当前末尾 */
	f->pullMode = 0;
	f->pullLeft = 0;
}

static void f_read_issue_(NetFile *f, int want)
{
	NetOp *op = (NetOp *)calloc(1, sizeof(NetOp));
	char *buf;

	if (!op) { f_pump_done_(f); return; }
	buf = (char *)malloc((size_t)want);
	if (!buf) { free(op); f_pump_done_(f); return; }
	op->kind = NET_OP_FILE_READ;
	op->file = f;
	op->buf = buf;
	op->bufCap = want;
	op->gen = f->gen;
	op->ov.Offset = (DWORD)(f->readPos & 0xFFFFFFFFu);
	op->ov.OffsetHigh = (DWORD)(f->readPos >> 32);
	f->reading = 1;
	if (!ReadFile(f->h, buf, (DWORD)want, NULL, &op->ov) &&
	    GetLastError() != ERROR_IO_PENDING) {
		f->reading = 0;
		free(buf);
		free(op);
		if (++f->readFails > FILE_READ_FAIL_MAX) {
			f_emit_error_(f, UI_NET_E_INTERNAL, "read failed");
			return;
		}
		f_reconcile_(f, 0);
	}
}

static void f_pump_(NetFile *f)
{
	if (f->dead || f->h == INVALID_HANDLE_VALUE) return;
	if (!f->watch && f->pullMode == 0) return;   /* 拉模式空闲: 不自动读 */
	while (!f->reading) {
		uint64_t avail;
		int want;

		if (f->size <= f->readPos) { f_pump_done_(f); return; }
		avail = f->size - f->readPos;
		want = avail > (uint64_t)f->chunk ? f->chunk : (int)avail;
		if (f->pullMode == 1) {
			if (f->pullLeft <= 0) { f_pump_done_(f); return; }
			if (want > f->pullLeft) want = f->pullLeft;
		}
		f_read_issue_(f, want);
		return;
	}
}

/* 读完成后续: 刷新大小, 有新数据就继续泵 */
static void f_after_read_(NetFile *f)
{
	LARGE_INTEGER li;

	if (f->dead || f->h == INVALID_HANDLE_VALUE) return;
	if (GetFileSizeEx(f->h, &li)) {
		uint64_t ns = (uint64_t)li.QuadPart;
		if (ns < f->size) {
			f->size = ns;
			f->readPos = 0;
			f->pullGot = 1;
			f_emit_change_(f, NET_EV_FILE_CHANGED, UI_FILE_F_TRUNCATED, ns);
		} else if (ns > f->size) {
			f->size = ns;
			f_emit_change_(f, NET_EV_FILE_CHANGED, UI_FILE_F_APPEND, ns);
		}
	}
	f_pump_(f);
}

/* ── 换文件 ─────────────────────────────────────────────────────────── */

static void f_apply_replace_(NetFile *f)
{
	if (f->newH == INVALID_HANDLE_VALUE) { f->replacing = 0; return; }
	if (f->h != INVALID_HANDLE_VALUE) CloseHandle(f->h);
	f->h = f->newH;
	f->newH = INVALID_HANDLE_VALUE;
	f->vol = f->newVol;
	f->idx = f->newIdx;
	f->size = f->newSize;
	f->readPos = 0;
	f->replacing = 0;
	f->gone = 0;
	f->pullGot = 1;
	f_emit_change_(f, NET_EV_FILE_CHANGED, UI_FILE_F_REPLACED, f->size);
	f_pump_(f);
}

/* 对账: 打开同名文件, 比对身份与大小; 只信这两样, 不信通知内容 */
static void f_reconcile_(NetFile *f, int resync)
{
	HANDLE nh;
	BY_HANDLE_FILE_INFORMATION bi;
	LARGE_INTEGER li;
	uint64_t ns;
	DWORD vol;
	ULONGLONG idx;

	if (f->dead) return;

	nh = CreateFileW(f->path, GENERIC_READ,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		NULL, OPEN_EXISTING,
		FILE_FLAG_OVERLAPPED | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
	if (nh == INVALID_HANDLE_VALUE) {
		if (f->h == INVALID_HANDLE_VALUE) {
			f_emit_error_(f, UI_NET_E_INTERNAL, "file open lost");
			return;
		}
		if (f->lifecycle && !f->gone) {
			f->gone = 1;
			f_emit_change_(f, NET_EV_FILE_CHANGED, UI_FILE_F_GONE, 0);
		}
		return;
	}
	if (!GetFileInformationByHandle(nh, &bi) || !GetFileSizeEx(nh, &li) ||
	    (bi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
		CloseHandle(nh);
		return;
	}
	ns = (uint64_t)li.QuadPart;
	vol = bi.dwVolumeSerialNumber;
	idx = ((ULONGLONG)bi.nFileIndexHigh << 32) | bi.nFileIndexLow;

	if (f->h == INVALID_HANDLE_VALUE) {
		if (CreateIoCompletionPort(nh, f->io->iocp, 0, 0) == NULL) {
			CloseHandle(nh);
			return;
		}
		f->h = nh;
		f->vol = vol;
		f->idx = idx;
		f->size = ns;
		f->pullGot = 1;
		f_emit_change_(f, NET_EV_FILE_CHANGED, UI_FILE_F_REPLACED, ns);
		f_pump_(f);
		return;
	}

	/* 消失后重新出现: 同身份就接着读, 不同身份走替换 */
	if (f->gone) {
		f->gone = 0;
		if (vol == f->vol && idx == f->idx) {
			CloseHandle(nh);
			if (ns < f->size) f->readPos = 0;
			f->size = ns;
			f->pullGot = 1;
			f_emit_change_(f, NET_EV_FILE_CHANGED, UI_FILE_F_REPLACED, ns);
			f_pump_(f);
			return;
		}
	}

	if (vol != f->vol || idx != f->idx) {
		/* 身份变了 = 删除/改名重建: 暂存新句柄, 先读完旧文件尾巴 */
		if (CreateIoCompletionPort(nh, f->io->iocp, 0, 0) == NULL) {
			CloseHandle(nh);
			return;
		}
		if (f->newH != INVALID_HANDLE_VALUE) CloseHandle(f->newH);
		f->newH = nh;
		f->newVol = vol;
		f->newIdx = idx;
		f->newSize = ns;
		f->replacing = 1;
		if (f->readPos < f->size) {
			f_pump_(f);         /* 完成回调里再切换 */
			return;
		}
		f_apply_replace_(f);
		return;
	}

	/* 同一文件 */
	CloseHandle(nh);
	if (resync && f->lifecycle)
		f_emit_change_(f, NET_EV_FILE_CHANGED, UI_FILE_F_RESYNC, f->size);
	if (ns < f->size) {
		f->size = ns;
		f->readPos = 0;
		f->pullGot = 1;
		f_emit_change_(f, NET_EV_FILE_CHANGED, UI_FILE_F_TRUNCATED, ns);
		f_pump_(f);
	} else if (ns > f->size) {
		f->size = ns;
		f_emit_change_(f, NET_EV_FILE_CHANGED, UI_FILE_F_APPEND, ns);
		f_pump_(f);
	}
}

/* ── 目录监控 ───────────────────────────────────────────────────────── */

static NetFileWatch *f_watch_find_(NetIo *io, const WCHAR *dir)
{
	NetFileWatch *w;
	for (w = io->watches; w; w = w->next)
		if (!w->dead && f_dir_eq_(w->dir, dir)) return w;
	return NULL;
}

static int f_watch_arm_(NetFileWatch *w)
{
	if (!w || w->dead || w->h == INVALID_HANDLE_VALUE || !w->op) return 0;
	memset(&w->op->ov, 0, sizeof(w->op->ov));
	if (!ReadDirectoryChangesW(w->h, w->op->buf, (DWORD)w->op->bufCap, FALSE,
			FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE |
			FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_CREATION,
			NULL, &w->op->ov, NULL)) {
		Log_Write("[file] ReadDirectoryChangesW failed %d", GetLastError());
		return 0;
	}
	w->arming = 1;
	return 1;
}

static NetFileWatch *f_watch_get_(NetFile *f)
{
	NetFileWatch *w;
	NetOp *op;
	char *buf;
	HANDLE h;

	if (!f->dir) return NULL;
	w = f_watch_find_(f->io, f->dir);
	if (w) return w;

	h = CreateFileW(f->dir, FILE_LIST_DIRECTORY,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		NULL, OPEN_EXISTING,
		FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
	if (h == INVALID_HANDLE_VALUE) {
		Log_Write("[file] open dir failed %d", GetLastError());
		return NULL;
	}
	if (CreateIoCompletionPort(h, f->io->iocp, 0, 0) == NULL) {
		CloseHandle(h);
		return NULL;
	}
	w = (NetFileWatch *)calloc(1, sizeof(NetFileWatch));
	op = (NetOp *)calloc(1, sizeof(NetOp));
	buf = (char *)malloc(FILE_NOTIFY_CAP);
	if (!w || !op || !buf) {
		free(w); free(op); free(buf);
		CloseHandle(h);
		return NULL;
	}
	w->io = f->io;
	w->h = h;
	w->dir = f_dupw_(f->dir);
	if (!w->dir) {
		free(w); free(op); free(buf);
		CloseHandle(h);
		return NULL;
	}
	op->kind = NET_OP_FILE_NOTIFY;
	op->fwatch = w;
	op->buf = buf;
	op->bufCap = FILE_NOTIFY_CAP;
	w->op = op;
	w->next = f->io->watches;
	f->io->watches = w;
	f_watch_arm_(w);
	return w;
}

static void f_on_notify_(NetIo *io, NetOp *op, DWORD bytes, DWORD st)
{
	NetFileWatch *w = op->fwatch;
	NetFile *hits[64];
	int n = 0, i, overflow = 0;

	if (!w) { free(op->buf); free(op); return; }
	if (w->dead || op != w->op) {   /* 已销毁 watcher 的迟到包 */
		f_watch_free_(w);
		return;
	}
	w->arming = 0;

	if (st == FILE_ST_NOTIFY_ENUM_DIR) {
		overflow = 1;
	} else if (st == 0 && bytes > 0) {
		BYTE *p = (BYTE *)op->buf;
		for (;;) {
			FILE_NOTIFY_INFORMATION *ni = (FILE_NOTIFY_INFORMATION *)p;
			NetFile *f;
			for (f = io->files; f && n < 64; f = f->next) {
				int dup = 0, k;
				if (f->dead || f->w != w) continue;
				if (!f_name_eq_(ni->FileName,
						(int)(ni->FileNameLength / sizeof(WCHAR)), f->name))
					continue;
				for (k = 0; k < n; k++) if (hits[k] == f) { dup = 1; break; }
				if (!dup) hits[n++] = f;
			}
			if (!ni->NextEntryOffset) break;
			p += ni->NextEntryOffset;
		}
	}

	f_watch_arm_(w);                /* 先重挂, 再对账 */

	if (overflow) {
		NetFile *f;
		for (f = io->files; f; f = f->next)
			if (!f->dead && f->w == w) f_reconcile_(f, 1);
		return;
	}
	for (i = 0; i < n; i++) f_reconcile_(hits[i], 0);
}

/* ── 命令处理 (IO 线程) ─────────────────────────────────────────────── */

static void f_cmd_watch_(NetIo *io, uint64_t id, int on)
{
	NetFile *f = f_by_id_(io, id);

	if (!f || f->dead) return;
	if (on) {
		if (f->watch) {          /* 已开启: 只补一次泵读 */
			f->pullMode = 2;
			f->pullGot = 0;
			f_pump_(f);
			return;
		}
		if (!f->w) {
			f->w = f_watch_get_(f);
			if (!f->w) {
				f_emit_error_(f, UI_NET_E_INTERNAL, "watch unavailable");
				return;
			}
		}
		f->w->refs++;
		if (!f->w->arming) f_watch_arm_(f->w);
		f->watch = 1;
		f->pullMode = 2;
		f->pullGot = 0;
		f_pump_(f);
	} else {
		NetFileWatch *w = f->w;
		f->watch = 0;
		f->pullMode = 0;
		if (w) {
			f->w = NULL;
			if (--w->refs <= 0) f_watch_destroy_(w);
		}
	}
}

static void f_cmd_open_(NetIo *io, uint64_t id, NetFileCmd *a)
{
	NetFile *f;
	HANDLE h;
	BY_HANDLE_FILE_INFORMATION bi;
	LARGE_INTEGER li;
	WCHAR *full;

	if (!a->path) { f_emit_error_id_(io, id, UI_NET_E_PARAM, "no path", 1); return; }
	full = f_fullpath_(a->path);
	if (!full) { f_emit_error_id_(io, id, UI_NET_E_PARAM, "bad path", 1); return; }

	h = CreateFileW(full, GENERIC_READ,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		NULL, OPEN_EXISTING,
		FILE_FLAG_OVERLAPPED | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
	if (h == INVALID_HANDLE_VALUE) {
		Log_Write("[file] open failed %d", GetLastError());
		f_emit_error_id_(io, id, UI_NET_E_PARAM, "open failed", 1);
		free(full);
		return;
	}
	if (!GetFileInformationByHandle(h, &bi) || !GetFileSizeEx(h, &li) ||
	    (bi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
		CloseHandle(h);
		f_emit_error_id_(io, id, UI_NET_E_PARAM, "not a file", 1);
		free(full);
		return;
	}
	if (CreateIoCompletionPort(h, io->iocp, 0, 0) == NULL) {
		CloseHandle(h);
		f_emit_error_id_(io, id, UI_NET_E_INTERNAL, "iocp bind failed", 1);
		free(full);
		return;
	}

	f = (NetFile *)calloc(1, sizeof(NetFile));
	if (!f) {
		CloseHandle(h);
		f_emit_error_id_(io, id, UI_NET_E_OOM, "oom", 1);
		free(full);
		return;
	}
	f->id = id;
	f->io = io;
	f->h = h;
	f->newH = INVALID_HANDLE_VALUE;
	f->path = full;
	f->dir = f_dirname_(full);
	f->name = f_basename_(full);
	f->chunk = a->chunk;
	f->lifecycle = a->lifecycle;
	f->vol = bi.dwVolumeSerialNumber;
	f->idx = ((ULONGLONG)bi.nFileIndexHigh << 32) | bi.nFileIndexLow;
	f->size = (uint64_t)li.QuadPart;
	f->readPos = a->fromEnd ? f->size : 0;
	f->next = io->files;
	io->files = f;

	f_emit_change_(f, NET_EV_FILE_OPENED, 0, f->size);
	if (a->watch) f_cmd_watch_(io, id, 1);
}

static void f_cmd_read_(NetIo *io, uint64_t id, int maxBytes)
{
	NetFile *f = f_by_id_(io, id);

	if (!f || f->dead) return;
	if (maxBytes <= 0 || maxBytes > f->chunk) maxBytes = f->chunk;
	if (f->pullMode != 1) {
		f->pullMode = 1;
		f->pullLeft = 0;
		f->pullGot = 0;
	}
	if (maxBytes > f->pullLeft) f->pullLeft = maxBytes;
	if (!f->reading) f_pump_(f);
}

static void f_cmd_seek_(NetIo *io, uint64_t id, uint64_t off)
{
	NetFile *f = f_by_id_(io, id);

	if (!f || f->dead) return;
	f->readPos = off;
	if (f->reading) f->gen++;   /* 在途包数据作废, 完成后从新位置继续 */
	else if (f->watch) f_pump_(f);
}

static void f_cmd_close_(NetIo *io, uint64_t id)
{
	NetFile *f = f_by_id_(io, id);

	if (!f || f->dead) return;
	f->dead = 1;
	f->pullMode = 0;
	if (f->w) {
		NetFileWatch *w = f->w;
		f->w = NULL;
		if (--w->refs <= 0) f_watch_destroy_(w);
	}
	if (f->h != INVALID_HANDLE_VALUE) CancelIoEx(f->h, NULL);
	if (!f->reading) f_free_(f);    /* 在途读完成时释放 */
}

static void net_file_on_cmd(NetIo *io, NetCmd *c)
{
	NetFileCmd *a = (NetFileCmd *)c->p;
	if (!a) return;
	switch (c->type) {
	case NET_CMD_FILE_OPEN:  f_cmd_open_(io, c->id, a); break;
	case NET_CMD_FILE_CLOSE: f_cmd_close_(io, c->id); break;
	case NET_CMD_FILE_READ:  f_cmd_read_(io, c->id, a->maxBytes); break;
	case NET_CMD_FILE_SEEK:  f_cmd_seek_(io, c->id, a->offset); break;
	case NET_CMD_FILE_WATCH: f_cmd_watch_(io, c->id, a->enable); break;
	default: break;
	}
}

static void net_file_cmd_free(NetCmd *c)
{
	NetFileCmd *a = (NetFileCmd *)c->p;
	if (a) {
		if (a->path) free(a->path);
		free(a);
		c->p = NULL;
	}
}

/* ── 完成派发 (IO 线程) ─────────────────────────────────────────────── */

static void net_file_on_completion(NetIo *io, NetOp *op, DWORD bytes, DWORD st)
{
	if (op->kind == NET_OP_FILE_NOTIFY) {
		f_on_notify_(io, op, bytes, st);
		return;
	}
	if (op->kind == NET_OP_FILE_READ) {
		NetFile *f = op->file;
		if (!f) { free(op->buf); free(op); return; }
		f->reading = 0;
		if (f->dead) {              /* Close 期间的迟到包 */
			free(op->buf);
			free(op);
			f_free_(f);
			return;
		}
		if (op->gen != f->gen) {    /* Seek 前的旧包 */
			free(op->buf);
			free(op);
			f_pump_(f);
			return;
		}
		if (st == 0 && bytes > 0) {
			f->readFails = 0;
			f_emit_data_(f, op->buf, (int)bytes, f->readPos);
			f->readPos += bytes;
			f->pullGot = 1;
			if (f->pullMode == 1) f->pullLeft -= (int)bytes;
		}
		free(op->buf);
		free(op);
		if (st != 0 || bytes == 0) { /* 读失败/被截短: 对账 */
			f_reconcile_(f, 0);
			return;
		}
		if (f->replacing && f->readPos >= f->size) {
			f_apply_replace_(f);
			return;
		}
		f_after_read_(f);
		return;
	}
	free(op->buf);
	free(op);
}

static void net_file_cleanup_op(NetOp *op)
{
	if (!op) return;
	if (op->kind == NET_OP_FILE_NOTIFY && op->fwatch &&
	    op->fwatch->op == op)
		op->fwatch->op = NULL;
	if (op->buf) { free(op->buf); op->buf = NULL; }
}

static void net_file_cancel_all(NetIo *io)
{
	NetFile *f;
	NetFileWatch *w;

	for (f = io->files; f; f = f->next) {
		f->dead = 1;
		if (f->h != INVALID_HANDLE_VALUE) CancelIoEx(f->h, NULL);
	}
	for (w = io->watches; w; w = w->next) {
		w->dead = 1;
		if (w->h != INVALID_HANDLE_VALUE) CancelIoEx(w->h, NULL);
	}
}

static void net_file_free_all(NetIo *io)
{
	NetFile *f = io->files;
	NetFileWatch *w = io->watches;

	io->files = NULL;
	io->watches = NULL;
	while (f) {
		NetFile *n = f->next;
		if (f->h != INVALID_HANDLE_VALUE) CloseHandle(f->h);
		if (f->newH != INVALID_HANDLE_VALUE) CloseHandle(f->newH);
		if (f->path) free(f->path);
		if (f->dir) free(f->dir);
		free(f);
		f = n;
	}
	while (w) {
		NetFileWatch *n = w->next;
		w->next = NULL;
		f_watch_free_(w);
		w = n;
	}
}

/* ── GUI 侧 ─────────────────────────────────────────────────────────── */

static UiFileH *f_h_find_(UiNet *net, uint64_t id)
{
	UiFileH *h;
	for (h = net->fileList; h; h = h->next)
		if (h->id == id) return h;
	return NULL;
}

static void f_h_unlink_(UiNet *net, UiFileH *h)
{
	UiFileH **pp;
	for (pp = &net->fileList; *pp; pp = &(*pp)->next) {
		if (*pp == h) { *pp = h->next; return; }
	}
}

static int net_file_gui_dispatch(UiNet *net, NetEv *ev)
{
	UiFileH *h = f_h_find_(net, ev->id);

	if (!h || h->state == 3) return 1;   /* 已关闭: 吞掉 */
	switch (ev->type) {
	case NET_EV_FILE_OPENED: {
		NetFileChange *c = (NetFileChange *)ev->p;
		uint64_t size = c ? c->size : 0;
		ev->p = NULL;
		if (c) free(c);
		h->state = 1;
		if (h->cb.opened) h->cb.opened(h->user, size);
		break;
	}
	case NET_EV_FILE_DATA: {
		NetFileMsg *m = (NetFileMsg *)ev->p;
		const void *data = m && m->len > 0 ? m->data : NULL;
		int len = m ? m->len : 0;
		uint64_t off = m ? m->offset : 0;
		ev->p = NULL;
		if (m) free(m);
		if (h->cb.data) h->cb.data(h->user, data, len, off);
		break;
	}
	case NET_EV_FILE_CHANGED: {
		NetFileChange *c = (NetFileChange *)ev->p;
		int flags = c ? c->flags : 0;
		uint64_t size = c ? c->size : 0;
		ev->p = NULL;
		if (c) free(c);
		if (h->cb.changed) h->cb.changed(h->user, flags, size);
		break;
	}
	case NET_EV_FILE_ERROR: {
		NetFileChange *c = (NetFileChange *)ev->p;
		int fatal = c ? c->flags : 1;
		ev->p = NULL;
		if (c) free(c);
		if (fatal) h->state = 2;
		if (h->cb.error) h->cb.error(h->user, ev->code, ev->reason);
		break;
	}
	default:
		break;
	}
	return 1;
}

/* 弱注册: 与 UDP 相同, 逐项赋值, 未使用则整个 obj 被 /OPT:REF 剔除 */
static void f_install_(void)
{
	if (g_netFile.on_cmd) return;
	g_netFile.on_cmd = net_file_on_cmd;
	g_netFile.cmd_free = net_file_cmd_free;
	g_netFile.on_completion = net_file_on_completion;
	g_netFile.cleanup_op = net_file_cleanup_op;
	g_netFile.cancel_all = net_file_cancel_all;
	g_netFile.free_all = net_file_free_all;
	g_netFile.gui_dispatch = net_file_gui_dispatch;
}

/* ── 公开 API (GUI 线程) ────────────────────────────────────────────── */

void *UiFile_Open(UiNet *net, const char *path, const UiFileOptions *opt,
	const UiFileCallbacks *cb, void *user)
{
	UiFileH *h;
	NetCmd *cmd;
	NetFileCmd *a;
	uint64_t id;

	if (!net || !net->alive || !path || !path[0] || !cb) return NULL;
	f_install_();

	h = (UiFileH *)calloc(1, sizeof(UiFileH));
	cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	a = (NetFileCmd *)calloc(1, sizeof(NetFileCmd));
	if (!h || !cmd || !a) {
		free(h); free(cmd); free(a);
		return NULL;
	}
	a->path = f_widen_(path);
	if (!a->path) {
		free(h); free(cmd); free(a);
		return NULL;
	}
	if (opt) {
		a->fromEnd = opt->fromEnd ? 1 : 0;
		a->watch = opt->watch ? 1 : 0;
		a->chunk = opt->chunk;
		a->lifecycle = opt->lifecycle ? 1 : 0;
	}
	if (a->chunk <= 0) a->chunk = FILE_CHUNK_DEF;
	if (a->chunk < FILE_CHUNK_MIN) a->chunk = FILE_CHUNK_MIN;
	if (a->chunk > FILE_CHUNK_MAX) a->chunk = FILE_CHUNK_MAX;

	id = net->nextId++;
	if (net->nextId == 0) net->nextId = 1;
	h->id = id;
	h->net = net;
	h->cb = *cb;
	h->user = user;
	h->next = net->fileList;
	net->fileList = h;

	cmd->type = NET_CMD_FILE_OPEN;
	cmd->id = id;
	cmd->p = a;
	net_cmd_post(net, cmd);
	return h;
}

static int f_post_(UiFileH *h, int type, uint64_t offset, int arg)
{
	NetCmd *cmd;
	NetFileCmd *a;

	cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	a = (NetFileCmd *)calloc(1, sizeof(NetFileCmd));
	if (!cmd || !a) { free(cmd); free(a); return 0; }
	a->offset = offset;
	a->maxBytes = arg;
	a->enable = arg;
	cmd->type = type;
	cmd->id = h->id;
	cmd->p = a;
	net_cmd_post(h->net, cmd);
	return 1;
}

int UiFile_Read(void *handle, int maxBytes)
{
	UiFileH *h = (UiFileH *)handle;

	if (!h || (h->state != 0 && h->state != 1) || !h->net || !h->net->alive)
		return 0;
	return f_post_(h, NET_CMD_FILE_READ, 0, maxBytes);
}

int UiFile_Seek(void *handle, uint64_t offset)
{
	UiFileH *h = (UiFileH *)handle;

	if (!h || (h->state != 0 && h->state != 1) || !h->net || !h->net->alive)
		return 0;
	return f_post_(h, NET_CMD_FILE_SEEK, offset, 0);
}

int UiFile_Watch(void *handle, int enable)
{
	UiFileH *h = (UiFileH *)handle;

	if (!h || h->state == 2 || h->state == 3 || !h->net || !h->net->alive)
		return 0;
	return f_post_(h, NET_CMD_FILE_WATCH, 0, enable ? 1 : 0);
}

void UiFile_Close(void *handle)
{
	UiFileH *h = (UiFileH *)handle;

	if (!h) return;
	if (h->state != 3 && h->net && h->net->alive)
		f_post_(h, NET_CMD_FILE_CLOSE, 0, 0);
	h->state = 3;
	if (h->net) f_h_unlink_(h->net, h);
	free(h);
}

int UiFile_State(void *handle)
{
	UiFileH *h = (UiFileH *)handle;
	return h ? h->state : 3;
}
