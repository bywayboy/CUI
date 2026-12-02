# CUI 资源打包方案（ZIP + RC RCDATA + res://）

> 目标：把 svg / png / html / json 等资源目录打包成 ZIP，经 Windows RC
> （RCDATA）嵌入 exe；运行期零解压到临时目录，按需 INFLATE 读取；
> 图片等 URL 资源统一用 `res://` 走资源回调，`http(s)://` 仍走网络。
>
> 约束：0CRT、纯 C11、MSVC x64、Windows API，无第三方依赖。
> 压缩算法参照 `RemoteCtrl/agent/zip.c`（DEFLATE + ZIP32 写出），
> 解压（INFLATE）为本库自研实现。参考项目 WJLockScreenApp 使用
> `zipres.c` C 数组 + C++ unzip.cc，本方案不采用（见 §1.2）。

## 1. 总体设计

### 1.1 数据流

```
res\app\   (源资源目录: svg/png/html/json ...)
   │ 构建期: bin\cui_zip.exe  (DEFLATE 压缩, 确定性输出)
   ▼
build\app_res.zip
   │ 构建期: rc.exe 嵌入 (RCDATA, 非 C 数组)
   ▼
exe 内部资源  IDR_APP_RES (101)
   │ 运行期: FindResourceW / LockResource
   ▼
src\res\ 模块: EOCD/中央目录解析 → 按需 INFLATE → CRC32 校验
   ▼
res://icons/logo.svg  →  UiImage_LoadUrl 全局钩子 → UiRes_Load
```

### 1.2 为什么不是参考项目的做法

| | WJLockScreenApp（参考） | 本方案 |
|---|---|---|
| 嵌入方式 | `zipres.c` 字节数组编译进 exe | RC `RCDATA` 二进制资源 |
| 编译开销 | 每个字节变成 C 初始化器，cl 很慢 | rc.exe 直接拷贝，几乎为零 |
| 解压实现 | Lucian Wischik `unzip.cc`（C++/CRT） | 自研 C11 INFLATE，0CRT 兼容 |
| 依赖 | C++ 运行时 | 无 |

`RemoteCtrl/agent/zip.c` 只提供“打包”（压缩 + 写出 ZIP），没有解压代码；
其 DEFLATE（LZ77 两趟 + 固定/动态 Huffman）与 CRC32（slice-by-8）被移植到
`src/res/res_deflate.c`、`src/res/res_crc.c`，容器写出逻辑按本方案简化后
重写在 `src/res/res_zipwrite.c`。

### 1.3 接入方式（res:// 方案）

`UiImage_LoadUrl` 内新增进程级“资源 URI 处理器”：

```c
/* ui_image.h */
void UiImage_SetResHandler(UiImageFetchFn fn, void *user);
```

分派顺序（向后兼容）：

1. `img->fetch` —— 应用自带的 per-image provider（原逻辑不变）
2. `res://` 前缀 → 全局 res handler
3. `http://` / `https://` → UiHttp（原逻辑）
4. 其余 → 本地文件路径（原逻辑）

res handler 契约沿用 `UiImageFetchFn`：

- 返回 `1`：已同步给出字节（组件内 `free()` 释放）
- 返回 `0`：未认领（对 `res://` 视为失败，置 `UI_IMG_E_FILE`）
- 返回 `-1`：失败

由 `ui_res.c` 在 `UiRes_Attach*` 成功时自动注册、`UiRes_Detach` 时注销。
应用侧零接线：挂载后 Markdown 图片、设计器 runtime、生成代码里的
`fisurl()` 分支都自然支持 `res://`。

不采用“`ui_image.c` 直接调 `UiRes_Load`”的原因：会让所有链接 `ui_image`
的 target 强制链 res 模块，污染薄核心；不采用“仅 per-image provider”的
原因：Markdown / 设计器内部创建的 `UiImage` 拿不到 provider。

### 1.4 路径规则

- `res://icons/home.svg` 与 `res:/icons/home.svg` 等价；忽略 scheme 后前导 `/`
- 截掉 `?query` 与 `#fragment`
- `\` 归一为 `/`；ASCII 大小写不敏感；拒绝 `..` 组件、盘符与绝对路径
- 包内条目名为 UTF-8，`/` 分隔，与打包目录的相对路径一一对应

## 2. ZIP 格式约束（v1）

- ZIP32 only：条目 ≤ 65535，单文件 < 4GB，总包 < 4GB；超出打包工具直接报错
- 方法仅 0 (store) / 8 (deflate)；加密位、zip64 扩展、数据描述符一律拒绝
- 条目名 UTF-8，general purpose bit 11；无 extra 字段
- 确定性：DOS 时间戳固定 1980-01-01 00:00（`--mtime now` 可选覆盖）、
  条目按路径字节序排序、external attr 固定 ⇒ 相同输入产出相同字节，
  配合 `/Brepro` 可复现构建
- 不加密码/加密（参考项目的密码仅混淆，不提供保密）；需要时由业务层
  自行加密资源文件
- 单文件打包上限默认 64MB（`--max-file` 可调），不小于原大小的压缩结果
  自动降级为 store（png/jpg 不会被吹大）

## 3. 模块与文件

```
src\res\res_crc.h/.c         CRC32 IEEE, slice-by-8, 支持分段累计
src\res\res_deflate.h/.c     DEFLATE 压缩 (移植 zip.c: BitWriter/LZ77/Huffman)
src\res\res_inflate.h/.c     INFLATE 流式解压 (stored/fixed/dynamic, 32K 窗口)
src\res\res_zip.h/.c         ZIP32 读取: EOCD/中央目录/查找/一次性+流式读取
src\res\res_zipwrite.h/.c    ZIP32 确定性写出 (排序、固定时间、store/deflate)
src\res\ui_res.h/.c          挂载(RCDATA/内存/文件)、路径规范化、应用 API
src\res\ui_res_ui.c          注册 res:// 钩子; UiRes_Svg (GfxSvg 便捷函数)
tools\zip_pack.c             构建工具 CLI (cui_zip.exe)
tests\res_test.c             内核/挂载/RCDATA/负例/确定性测试
samples\zipres.c             样例: 挂载/条目预览/res:// SVG/流式/负例
res\app\...                  示例资源 (svg/html/json/txt)
build\res.mk, app_res.rc     build.cmd 生成 (资源清单 + 绝对路径 rc)
```

分层：`res_*` 只依赖 windows.h 与 crtstub（malloc/free/memcpy），网络服务、
控制台工具可独立使用；`ui_res_ui.c` 才牵扯 UI 组件。

## 4. API

### 4.1 内核

```c
/* res_crc.h */
unsigned int Res_Crc32(unsigned int crc, const void *data, int len); /* 初值 0 */

/* res_deflate.h */
/* 返回 0 成功, *outLen 为压缩后长度; -1 参数/内存错误 */
int Res_Deflate(const void *in, int inLen, void *out, int outCap, int *outLen);

/* res_inflate.h */
/* 一次解压: 返回 0 成功且 *outLen 为实际解压长度; <0 错误 */
int Res_Inflate(const void *in, int inLen, void *out, int outCap, int *outLen);

/* 流式: 反复 Pull 直到返回 0 (流结束) */
typedef struct ResInflate ResInflate;
ResInflate *ResInflate_Create(const void *in, int inLen);
int  ResInflate_Pull(ResInflate *inf, void *out, int cap); /* >0 字节数, 0 结束, <0 错误 */
void ResInflate_Destroy(ResInflate *inf);
```

### 4.2 ZIP 读取

```c
typedef struct ResZip ResZip;
typedef struct ResZipEntry ResZipEntry;

ResZip *ResZip_Open(const void *data, int len);   /* 不拷贝, 调用方保活 */
void    ResZip_Close(ResZip *z);
int     ResZip_Count(const ResZip *z);
const char *ResZip_NameAt(const ResZip *z, int i);          /* 原地指针 */
const ResZipEntry *ResZip_Find(const ResZip *z, const char *name); /* 归一化匹配 */

int ResZip_EntrySize(const ResZipEntry *e);       /* 声明解压长度 */
int ResZip_EntryMethod(const ResZipEntry *e);     /* 0 / 8 */

void *ResZip_Load(ResZip *z, const ResZipEntry *e, int *outLen); /* malloc, 校验 CRC */

typedef struct ResZipFile ResZipFile;
ResZipFile *ResZip_OpenEntry(ResZip *z, const ResZipEntry *e);
int  ResZip_Read(ResZipFile *f, void *buf, int cap); /* 0 = EOF, <0 错误 */
int  ResZip_Size(ResZipFile *f);
void ResZip_CloseFile(ResZipFile *f);
```

### 4.3 ZIP 写出

```c
typedef int (*ResZipSink)(void *user, const void *data, int len); /* 0 = 中止 */

typedef struct ResZipWriter ResZipWriter;
ResZipWriter *ResZipWriter_Create(ResZipSink sink, void *user);
/* 立即压缩并暂存条目 (最多 64MB/条), 名字需为规范化 UTF-8 */
int ResZipWriter_Add(ResZipWriter *w, const char *name,
                     const void *data, int len, unsigned int dosTime);
int ResZipWriter_Finish(ResZipWriter *w);   /* 写中央目录 + EOCD */
void ResZipWriter_Destroy(ResZipWriter *w);
```

### 4.4 应用层

```c
#define UI_RES_RCDATA_ID 101

int  UiRes_AttachResource(HMODULE module, int rsrcId); /* NULL = 主 exe */
int  UiRes_AttachMemory(const void *zip, int len);     /* 不拷贝 */
int  UiRes_AttachFile(const wchar_t *path);            /* 开发期/热替换 */
void UiRes_Detach(void);
int  UiRes_Attached(void);
int  UiRes_Count(void);
const char *UiRes_PathAt(int index);
int  UiRes_Has(const char *uri);
void *UiRes_Load(const char *uri, int *outLen);        /* malloc, 调用方 free */
int  UiRes_Read(const char *uri, void *buf, int cap);

typedef struct UiResFile UiResFile;
UiResFile *UiRes_Open(const char *uri);
int  UiRes_ReadChunk(UiResFile *f, void *buf, int cap);
int  UiRes_Size(UiResFile *f);
void UiRes_Close(UiResFile *f);

/* ui_res_ui.c */
GfxSvg *UiRes_Svg(Gfx *gfx, const char *uri);          /* 接受带/不带 res:// */
```

调试覆盖：`CUI_RES_FILE=<zip 路径>` 环境变量在首次挂载时优先挂载该文件
（等价于热替换），开发期改资源无需重打包。

### 4.5 错误码

`UiRes_Attach*` 返回 0 成功；负值为 `RES_ZIP_E_*`（非 ZIP/损坏/不支持/
OOM/重复挂载）。`UiRes_Load` 失败返回 NULL 并可查询 `UiRes_LastError()`。

## 5. 运行时实现要点

- **挂载**：`FindResourceW/LockResource/SizeofResource` 得到只读内存，一次
  性解析 EOCD（从尾部向前扫 ≤64KB）与中央目录；条目数组保存相对内存的
  名字偏移，不复制名字。
- **查找**：ASCII 大小写不敏感，`\` 与 `/` 等价；查询前做规范化
  （去 scheme、去前导 `/`、截 query/fragment、拒绝 `..`）。
- **读取**：定位本地头 → 校验签名/名称/数据偏移；store 直接拷贝；
  deflate 走 `ResInflate`；输出超过声明 usize 立即中止（防 zip bomb）；
  结束按中央目录 CRC32 校验。
- **INFLATE**：LSB 首位读取；stored/fixed/dynamic 三型；32KB 环形窗口；
  `Pull` 可任意分片，内部状态机支持在同一次流上反复调用。
- **权限**：只读；`UiRes_Attach/Detach` 仅限 GUI 线程，读取 API 可多线程
  （各自独立 `UiResFile` 实例）。
- **性能**：挂载只做中央目录扫描；单条目惰性解压；典型 SVG 数千字节，
  解压微秒级。可选二期：16 条 / 8MB LRU 缓存（v1 不做）。

## 6. 构建管线

### 6.1 生成资源清单与 rc（build.cmd）

- 扫描 `res\app` 全部文件 → `build\res.mk`：`RES_FILES = ...绝对路径...`
- 生成 `build\app_res.rc`（绝对路径，规避 rc 相对路径歧义）：

```
#define IDR_APP_RES 101
IDR_APP_RES RCDATA "C:\...\build\app_res.zip"
```

- 0CRT `dumpbin` 检查列表加入 `cui_zip.exe`、`cui_res_test.exe`

### 6.2 build.mk

```make
RES_OBJS = $(OBJ)\res_crc.obj $(OBJ)\res_deflate.obj $(OBJ)\res_inflate.obj \
           $(OBJ)\res_zip.obj $(OBJ)\res_zipwrite.obj $(OBJ)\ui_res.obj \
           $(OBJ)\ui_res_ui.obj

$(OBJ)\zip_pack.obj: tools\zip_pack.c $(HEADERS) build.mk
	@cl $(CFLAGS) tools\zip_pack.c /Fo$@

$(BIN)\cui_zip.exe: $(OBJ)\crtstub.obj $(OBJ)\mem_avx2.obj $(OBJ)\heap.obj \
                    $(OBJ)\res_crc.obj $(OBJ)\res_deflate.obj \
                    $(OBJ)\res_zipwrite.obj $(OBJ)\zip_pack.obj
	@link $(LIBS_CON) /OUT:$@ $** kernel32.lib shell32.lib

$(RES_ZIP): $(RES_FILES) $(BIN)\cui_zip.exe
	@$(BIN)\cui_zip.exe --root res\app --out $(RES_ZIP) --mtime fixed

$(OBJ)\app_res.res: build\app_res.rc $(RES_ZIP)
	@rc /nologo /fo $@ build\app_res.rc
```

新增 `{src\res}.c{$(OBJ)}.obj` 推导规则；`RES_OBJS` 并入 `COMPILED_OBJS`。
需要资源的 target 追加 `$(RES_OBJS) $(OBJ)\app_res.res`（首批：
`cui_res_test.exe`；gallery / service 的内嵌资源用例列为二期）。

### 6.3 CLI

```
cui_zip --root <dir> --out <zip> [--mtime fixed|now] [--max-file <MB>]
```

输出 `[cui_zip] N files, X -> Y bytes`；失败返回非 0 并由 nmake 中止构建。

## 7. 测试计划（tests/res_test.c）

1. 内存构造 ZIP（`ResZipWriter`）：store 小文件、deflate 100KB（跨窗口、
   多块）、空文件、32KB 边界、UTF-8 中文名 → 挂载后逐条 memcmp + CRC
2. 流式读取：1 / 7 / 4096 字节三种粒度结果一致
3. 负例：损坏 EOCD、截断中央目录、CRC 被篡改、usize 小于实际、加密位、
   条目名含 `..` → 全部拒绝且不崩溃
4. 确定性：同一组条目打包两次，字节完全相同
5. RC 真实链路：`res\app` 由构建期打包并嵌入 `cui_res_test.exe`，
   `UiRes_AttachResource(NULL, 101)` 后 `UiRes_Load("res://icons/logo.svg")`
6. 外部交叉验证：`cui_zip` 产物用 PowerShell `Expand-Archive` 解出，
   与原文件逐字节一致（开发验证步骤）

## 8. 里程碑

| 阶段 | 内容 | 验收 |
|---|---|---|
| M1 | crc/deflate/inflate/zip 读写内核 + 内存用例 | `res_test` 全绿；产物可被 Expand-Archive 解开 |
| M2 | `ui_res` 挂载 + `res://` 钩子 + RC 链路 | 资源内嵌读取通过 |
| M3 | `cui_zip`、build 管线、0CRT 检查、文档 | 全量 build OK，dumpbin 无 CRT 导入 |

## 9. 风险与取舍

- **INFLATE 为全新实现**：唯一无参考的算法核心；用固定/动态双路径、
  多粒度流式与负例覆盖降低风险，出错只返回错误码，不崩溃。
- **RC 路径**：由 build.cmd 生成绝对路径 rc 规避歧义。
- **大资源**：单条 64MB 上限（v1 无 ZIP64）；需要更大资源时拆多包。
- **不做加密**：参考项目的密码不提供保密能力；需要时由业务层加密。
