/*
 * gallery_index.h - 画廊全局 API 搜索
 *
 * 三个文件的分工:
 *   gallery_index.h        本文件, 手写: 类型 + 查询接口
 *   gallery_index_data.c   自动生成 (tools\gen_api_index.c), 只放符号表, 勿手改
 *   gallery_index.c        手写: 查询实现 + 页面别名表
 *
 * 符号表覆盖 src/ui 与 src/net 的公开头文件声明。头文件新增 API 后需要
 * 重新生成 (bin\cui_gen_api.exe), 否则搜不到; --check 是漂移门禁。
 */
#ifndef CUI_GALLERY_INDEX_H
#define CUI_GALLERY_INDEX_H

/* 符号种类, 与生成器的 kind 字段一致 */
enum {
	GAPI_FN = 0,
	GAPI_STRUCT,
	GAPI_UNION,
	GAPI_ENUM,
	GAPI_TYPEDEF
};

typedef struct GalleryApiSym {
	const char *name;
	const char *sig;      /* 头文件里的声明原文 (含返回类型与参数) */
	const char *header;   /* 相对 src/ 的路径, 如 ui/ui_udp.h */
	int line;
	int kind;             /* GAPI_* */
	int page;             /* PG_* 或 -1 = 所属模块尚无画廊页 */
} GalleryApiSym;

extern const GalleryApiSym kGalleryApiSyms[];
extern const int kGalleryApiSymCount;

/* 命中: sym == NULL 表示只命中页面别名 (没有对应符号) */
typedef struct GalleryApiHit {
	const GalleryApiSym *sym;
	int page;
	int score;            /* 越大越靠前 */
} GalleryApiHit;

/*
 * 按查询串搜索符号名/声明原文/头文件与页面别名, 结果按 score 降序写入 out
 * (最多 cap 条), 返回写入条数。q 去空白后为空时返回 0。
 * 查询串按 UTF-8 处理: 中文别名与 ASCII 标识符都能匹配。
 */
int GalleryApi_Search(const char *q, GalleryApiHit *out, int cap);

#endif /* CUI_GALLERY_INDEX_H */