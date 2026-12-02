# CUI MySQL 客户端设计方案

> 状态：设计待评审（2026-12-01）
> 目标：在 0CRT、0 第三方依赖约束下，为 CUI 增加 MySQL 客户端协议层与配套样例，
> 复用现有 `src/net` 的 IOCP 单 IO 线程模型，不引入 libmysqlclient / mariadb-connector
> 或任何 OpenSSL / curl 类库。
> 关联：`src/net/*`（复用）、`src/ui/ui_net.*`（扩展）、`samples/mysql.c`（新增）、
> `tests/mysql_test.c`（新增）、`build.mk`、`docs/CUI-网络层-设计方案.md`

## 1. 目标与非目标

### 1.1 目标

为 CUI 应用提供「连接 MySQL / MariaDB → 认证 → 执行 SQL → 拿结果」的异步 API，
全部回调在 GUI 线程，沿用 `UiNet` 的 `APC 归位` 模型，App 侧零锁。

| 能力 | 说明 |
| --- | --- |
| 连接与认证 | TCP 明文连接，支持 `mysql_native_password` 与 `caching_sha2_password` |
| 查询 | `COM_QUERY`，文本协议结果集（列定义 + 行 + OK/EOF） |
| 预处理语句 | `COM_STMT_PREPARE / EXECUTE / CLOSE`，二进制协议行 |
| 多结果集 | 单条多语句返回多个结果集，逐集回调 |
| 取消 / 关闭 | `UiMysql_Cancel`、`UiMysql_Close`，语义对齐 `UiHttp_Cancel` / `UiWs_Close` |
| 测试 | headless 协议编解码断言 + 可选真机联调样例 |

### 1.2 非目标（v1 明确不做）

- **TLS/SSL 连接**：现有 SChannel 是 HTTPS 客户端路径，MySQL TLS 握手是另一套握手后
  再协商的时序；v1 只做明文，文档注明不得用于公网未加密链路。
- **连接池 / 自动重连**：`UiNet` 的 HTTP keep-alive 池不适用；v1 单连接单会话，
  重连由应用显式发起。
- **事务语义封装**：不提供 `begin/commit/rollback` 高层 API，直接 `Query("BEGIN")` 即可。
- **压缩协议、LOAD DATA LOCAL INFILE、预备语句的 cursor 预取**：协议复杂度高、收益低。
- **写死服务端版本兼容矩阵以外的新认证插件**（如 `sha256_password`、`auth_socket`）。

### 1.3 已确认的技术决定

1. **复用而不新建 IO 线程**：MySQL 作为 `NetConn` 的新 kind 挂进现有 IOCP，
   不另开 `WSAEventSelect` 线程，避免线程模型分叉。
2. **协议编解码纯函数化**：包封装/解包、握手解析、结果集解析做成不依赖网络状态的函数，
   headless 直接喂字节断言，不连数据库也能测。
3. **认证算法用系统 BCrypt**：`net_base.c` 已有 `Net_Sha1` / `Net_Base64` / `Net_Random`，
   `net_tls.c` 已有 SHA-256（`BCRYPT_SHA256_ALGORITHM`）；抽取成通用原语供 MySQL 复用，
   仍属系统 API，不算第三方依赖。

## 2. 协议基础（实现速查）

### 2.1 包格式

MySQL 文本协议基于 TCP 的「包」：

```
[3 字节 payload 长度, 小端][1 字节序号 seq][payload ...]
```

- 单包 payload 上限 `0xFFFFFF`（16MB-1）；恰好该长度时后面必须再跟一个
  payload 长度为 0 的包。v1 收包按「累积到声明长度」重组，超过 64MB 直接报错
  (`UI_MYSQL_E_LIMIT`)，防止恶意包打爆内存。
- seq 在一次命令交互内从 0 递增，重发命令时重置为 0；实现里在每个命令起点清零，
  收包校验 seq 连续，不连续报 `UI_MYSQL_E_PROTO`。

### 2.2 握手时序（v1 支持两种插件）

```
Server → Client : Initial Handshake V10
                  (protocol=10, server version, thread id, auth-plugin-data-part-1,
                   charset, status, auth-plugin-name 如 "caching_sha2_password")
Client → Server : Handshake Response 41
                  (caps, max-packet, charset, user, auth-response, database, plugin name)
Server → Client : OK / AuthMoreData / ERR
```

- `mysql_native_password`：
  `auth_response = XOR(SHA1(password), SHA1(SHA1(password) + nonce))`，现有 `Net_Sha1` 足够。
- `caching_sha2_password`：
  `auth_response = XOR(SHA256(password), SHA256(SHA256(SHA256(password)) + nonce))`；
  服务端回 `AuthMoreData(0x01)` 后可能是 `fast auth success`、
  `perform full authentication`（需 RSA 公钥加密密码或走 TLS），或请求公钥。
  v1 策略：**支持 fast auth 路径**（缓存命中场景）；**full auth 路径若需传密码，
  用服务端下发的 RSA 公钥经 BCrypt 的 `BCRYPT_RSA_ALGORITHM` 做
  `RSAES_PKCS1_V1_5` 加密**，不引入 OpenSSL。若公钥请求失败返回明确错误
  (`UI_MYSQL_E_AUTH`)，由 App 决定是否改用 native 插件或提示用户。

### 2.3 结果集

文本协议结果集以「列数包」开头（lenenc 整数），随后 N 个「列定义包」，
一个 EOF 包，再是若干「行包」（每列一个 lenenc 字符串），最后 EOF 或 OK 包。
`CLIENT_DEPRECATE_EOF` 不协商（v1 关掉该 capability），始终按 EOF 收尾解析，简化状态机。

## 3. 总体架构

沿用网络层的三线程边界：

```
GUI 线程                          命令 (SLIST+IOCP wake)              IO 线程(唯一)
UiMysql* API ───────────────────────────────────────────────▶  NetConn(kind=NET_K_MYSQL)
      ◀──────────────────── QueueUserAPC(NetEv) ───────────────  mysql 状态机 + 包重组
   回调 (GUI 线程)
```

`/ 复用点`：

- `net_conn_new(io, NET_K_MYSQL, id)` 建连接；`net_conn_start` 走 DNS→CONNECT，
  **跳过 TLS 状态**（kind 判断见 `net_tls.c:407`，MySQL 不加 SChannel）。
- `net_conn_write()` 发送明文包；`net_tcp_recv()` 的 `conn->in` 缓冲喂给 MySQL 解析器。
- 完成回调分派见 `ui_net.c:483-515` 的 `kind` 分支，新增 `NET_K_MYSQL → net_mysql_on_plain/on_event`。
- 定时器复用 `UiHeap`（`net_add_timer`），做连接/查询/读取超时。

`/ 新增文件`：

| 文件 | 职责 |
| --- | --- |
| `src/net/mysql/ui_mysql.h` | 公开 API（句柄、配置、回调、结果结构） |
| `src/net/mysql/mysql_proto.c/.h` | 纯函数：包封/解、lenenc、握手解析/响应构造、认证计算、列/行/OK/ERR 解析 |
| `src/net/mysql/net_mysql.c/.h` | 连接状态机（IO 线程），接 `NetConn` 与事件发射 |
| `src/net/mysql/ui_mysql.c` | GUI 侧 API 与回调派发（命令封装、句柄表、取消/关闭） |
| `samples/mysql.c` | 样例：连本机、建表、插入、查询、打印结果 |
| `tests/mysql_test.c` | headless 协议断言（包、握手、结果集、认证向量） |

为保持 `src/net` 目录现状清晰，MySQL 源码放在 `src/net/mysql/` 子目录，`build.mk` 增加
`MYSQL_OBJS` 组，仅链接 `cui_mysql.exe` 与 `cui_mysql_test.exe` 时使用，不进入 `CORE_OBJS`，
避免给所有 exe 增加体积（与 `gfx_rich` 可选模块的处理一致）。

## 4. 公开 API 设计

```c
typedef struct UiMysql UiMysql;   /* 不透明, App 持有 */

typedef struct UiMysqlConfig {
    int connectTimeoutMs;   /* 默认 5000 */
    int queryTimeoutMs;     /* 默认 15000, 0=不限 */
    const char *database;   /* 可 NULL */
    const char *charset;    /* 默认 "utf8mb4" */
    int trace;              /* 1=写 Log */
} UiMysqlConfig;

/* 结果集: 回调内借用, 返回即失效; 需要留存请 App 自己复制 */
typedef struct UiMysqlField {
    const char *name;
    int type;               /* MYSQL_TYPE_* 子集 */
    unsigned flags;
} UiMysqlField;

typedef struct UiMysqlRow {
    const char * const *cols;  /* 每项指向文本字节, 可含 \0 时看 len */
    const int *lens;
    int count;
} UiMysqlRow;

typedef struct UiMysqlResult {
    int error;              /* UiMysqlErr */
    uint64_t affectedRows;
    uint64_t lastInsertId;
    int fieldCount;
    const UiMysqlField *fields;
    int warningCount;
    const char *info;
} UiMysqlResult;

/* 调用约定与 UiHttp_Send 对齐 */
typedef void (*UiMysqlConnectCb)(void *user, int error, const char *serverVer);
typedef void (*UiMysqlQueryCb)(void *user, const UiMysqlResult *r);
typedef void (*UiMysqlRowCb)(void *user, const UiMysqlRow *row);
typedef void (*UiMysqlDoneCb)(void *user, int error);   /* 结果集结束 */

UiMysql *UiMysql_Create(UiNet *net, const UiMysqlConfig *cfg); /* GUI 线程 */
void     UiMysql_Destroy(UiMysql *m);
void     UiMysql_Connect(UiMysql *m, const char *host, unsigned short port,
                         const char *user, const char *password,
                         UiMysqlConnectCb cb, void *user);
uint64_t UiMysql_Query(UiMysql *m, const char *sql,
                       UiMysqlQueryCb meta, UiMysqlRowCb row, UiMysqlDoneCb done,
                       void *user);
int      UiMysql_Cancel(UiMysql *m, uint64_t queryId);
void     UiMysql_Close(UiMysql *m);
```

`UiMysql` 复用传入的 `UiNet` 的 IO 线程与句柄基础设施，多个 `UiMysql` 实例可共享一个
`UiNet`，通过 `id` 区分连接；销毁规则与 `UiNet_Destroy` 一致——返回后保证无回调。

## 5. 状态机与数据流

### 5.1 连接状态（IO 线程）

```
MYSQL_S_IDLE → MYSQL_S_DNS/CONNECT(复用 net_conn_start)
             → MYSQL_S_HANDSHAKE(等 server greeting → 发 response → 等 OK)
             → MYSQL_S_READY
             → MYSQL_S_QUERY(发命令 → 收结果)
             → MYSQL_S_CLOSING → MYSQL_S_DEAD
```

`net_mysql_on_plain(conn, data, len)` 每次从 `conn->in` 取数据，按「重组缓冲区 +
状态」推进；一次 TCP 收包可能含多个 MySQL 包，也可能一个包分多次到达，解析器必须
按长度指针循环消费，不留半包在事件里（与 `net_http_on_plain` 的缓冲模型一致）。

### 5.2 查询流水线

```
COM_QUERY → 列数包 → N×列定义 → EOF → 行包×M → EOF/OK
           ↑ 每个阶段推进 state，行包逐条经 NetEv 投递给 GUI 的 UiMysqlRowCb
```

- 大结果集：行包逐条投递（每条一个 `NetEv`），避免一次性堆出全部行；`row` 回调返回后
  缓冲区即失效，与 HTTP body 借用语义一致。
- 多结果集：服务端返回 OK 且 `status & SERVER_MORE_RESULTS_EXISTS` 时重置状态机，
  连续回调多个 `meta/done` 对。
- 取消：`UiMysql_Cancel` 从 GUI post `NET_CMD_MYSQL_CANCEL`，IO 线程终止读取并回
  `UI_NET_E_CANCEL`，行为对齐 HTTP。

### 5.3 错误处理

新增错误码加入 `UiNetErr` 尾部：`UI_NET_E_MYSQL_PROTO`、`UI_NET_E_MYSQL_AUTH`、
`UI_NET_E_MYSQL_SERVER`（服务端 ERR 包，带 SQLSTATE 与 message）、
`UI_NET_E_MYSQL_LIMIT`。所有分支可通过 `UiNet_StrError` 取可读文本。
服务端 ERR 包的 message 复制到事件结构随回调传出（回调内有效）。

## 6. 内存与 0CRT 约束

- 动态缓冲复用 `NetBuf`（`net_base.h`），认证与结果集全部 `malloc/free`（crtstub 提供）。
- 字符串处理用 `Net_StrCopy/Net_MemFind` 等现有工具，不引入 `strdup`/`snprintf` 之外的 CRT。
- SHA-1 复用 `Net_Sha1`；SHA-256 从 `net_tls.c:78` 抽取为 `Net_Sha256` 放 `net_base.c`；
  RSA 公钥加密新增 `Net_RsaEncryptPkcs1`（BCrypt），只在 full auth 路径调用。
- 所有长生命周期缓冲归属明确：`mysql_proto` 纯函数不分配跨调用内存；连接级缓冲随
  `NetConn` 释放；事件级缓冲随 `NetEv` 释放，杜绝悬挂借用。

## 7. 测试与验证

### 7.1 headless 协议断言（必须，不依赖数据库）

`tests/mysql_test.c` 覆盖：

- 包封/解：长度小端、seq 递增、16MB 边界与分片重组；
- lenenc 整数：1/3/4/9 字节编码与解码，NULL 值（`0xFB`）；
- 握手 V10 解析：native 与 caching_sha2 两种 plugin 名；
- 认证向量：native 用 RFC 已知 password/nonce 向量，sha2 用固定输入自检
  （与 Python `hashlib` 结果对照后写死期望值）；
- 结果集样例字节流：列数→列定义→EOF→行→EOF→OK，逐字段断言；
- ERR 包解析：SQLSTATE、error code、message；
- 状态机纯逻辑：一次收包多消息、半包跨两次到达、seq 错位报错。

### 7.2 真机联调（可选，需本地 MySQL）

`cui_mysql.exe` 样例连接 `127.0.0.1:3306`，执行：

```sql
DROP TABLE IF EXISTS cui_demo;
CREATE TABLE cui_demo (id INT PRIMARY KEY AUTO_INCREMENT, name VARCHAR(64));
INSERT INTO cui_demo(name) VALUES ('alpha'), ('beta');
SELECT id, name FROM cui_demo;
```

断言返回 2 行、列名 `id/name`、值 `alpha/beta`；两种认证插件各测一次。

### 7.3 交付校验

- 全量构建 0 警告；`dumpbin /imports` 确认新增 exe 无 CRT / 无 libmysql 依赖；
- 全仓测试 0 失败；无数据库环境下 `mysql_test` 仍全通过。

## 8. 里程碑

| 阶段 | 内容 | 验收 |
| --- | --- | --- |
| M1 | 包格式 + lenenc + 握手解析 + native 认证 + Connect | 能连上 `mysql_native_password` 账号 |
| M2 | `COM_QUERY` + 文本结果集 + 错误包 | `mysql_test` 结果集断言通过；样例能查表 |
| M3 | caching_sha2（fast auth + RSA full auth）+ 多结果集 + 取消/关闭 | 两种插件都能连 |
| M4 | `COM_STMT_PREPARE/EXECUTE/CLOSE` 二进制协议 + 文档/白皮书 | 预处理查询通过 |

## 9. 风险与对策

| 风险 | 对策 |
| --- | --- |
| caching_sha2 full auth 的 RSA 实现细节多 | 用 BCrypt `RSAES_PKCS1_V1_5`，先用已知向量自检；失败明确报错，不静默降级 |
| MySQL 8 默认只开 sha2，账号降权麻烦 | 样例文档给出 `ALTER USER ... IDENTIFIED WITH mysql_native_password` 的本地测试指引 |
| 大结果集内存 | 行逐条回调不缓存；单包 64MB 上限；查询超时可取消 |
| 与 HTTPS 共用 `UiNet` 的 kind 分支 | 严格按 kind 新增分支，不改动 HTTP/WS 既有路径（符合「不碰 shared」约定） |
| 明文密码风险 | 文档明确 v1 仅用于本机/内网；TLS 列为 v2 |

## 10. 待确认

1. v1 是否必须支持 `caching_sha2_password` 的 full auth（RSA）？如可只支持
   fast auth + native，则 M3 可显著缩小。
2. 是否需要预处理语句（M4）进入 v1 范围？
3. 样例是否需要图形界面展示查询结果，还是仅控制台打印？
