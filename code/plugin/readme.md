# 插件加载模块

最近同步于2026-12-01.

本模块通过 ABI v2 接收 /api/version 的 HTTP 请求,支持 SIGHUP 触发运行时版本切换.升级时同步编译宿主和新插件并重启一次.操作步骤见 [热更新指南](../../docs/plugin-hot-reload-guide.md).

在本地 config/server.toml 中配置:

```toml
[plugin]
enabled = true
path = "../plugins/business.v3.so"
```

相对路径以 TOML 文件所在目录为基准.默认禁用,禁用时保留主程序内置版本文本;启用后在创建监听和工作线程之前加载,失败返回非零退出码.连接持有 PluginManager,每次请求取得当前模块快照,HTTP 和 HTTPS 使用同一业务分派路径.

主程序匹配 /api/version 后把请求交给插件.当前 business.cpp 支持 GET 和 HEAD,其他方法返回 405 和 Allow.插件执行失败时宿主记录原因并返回通用 HTTP 500.页面文件和登录注册由宿主业务层处理.

| 文件 | 职责 |
| --- | --- |
| `plugin_api.h` | 主程序与插件共同使用的 C 接口 |
| `hostservices_api.h` | 日志和数据库服务的 C 接口,两项服务分别管理版本 |
| `hostservices.h/.cpp` | 服务查找、日志适配与每次请求的 SQL 资源管理 |
| `module.h/.cpp` | 库句柄、函数表和插件实例的 RAII 管理 |
| `pluginmanager.h/.cpp` | 当前版本发布、请求快照和串行重载 |
| `pluginreloader.h/.cpp` | 独立重载线程、任务合并和退出等待 |
| `../../plugins/business.cpp` | 当前返回版本文本的插件实现,单独编译 |
| `test/` | 独立加载程序、真实共享库和失败桩库回归 |

## 加载与调用

下面的 `request` 是宿主已完成解析的 `HttpRequest`.

```cpp
auto module = Module::Load("./plugins/business.v3.so");
HandlerResult result = module->Handle(request);
```

Load 按顺序完成 dlopen、dlsym、ABI 与函数表校验,再调用 create 并传入宿主服务表.加载失败抛异常,已取得的资源通过析构回收.空路径和含 NUL 的库路径直接拒绝.

RTLD_NOW 在加载时解析依赖符号,RTLD_LOCAL 不主动向随后加载的库发布插件符号.路径中的 `/` 表示按路径查找,独立调用时建议使用 `./plugins/...` 或绝对路径.详见 [dlopen 手册](https://man7.org/linux/man-pages/man3/dlopen.3.html).

dlsym 前先清除旧 dlerror,之后再次读取 dlerror 判断失败,入口地址还额外要求非空.详见 [dlsym 手册](https://man7.org/linux/man-pages/man3/dlsym.3.html).

## HTTP 接口与所有权

- `create()` 接收 Module 持有的 `TinywebHostApi`.插件可借用它直到 `destroy()` 返回.`getService()` 按名称和版本提供服务表.缺失的服务或版本输出空指针并返回 `TINYWEB_UNSUPPORTED`.
- `handle()` 接收方法、原始请求目标、path、query、头字段、原始正文以及宿主上下文.宿主按第一个问号拆开 path/query,保留原始编码.请求头名转小写,重复字段保持接收顺序.`hostContext` 可传给数据库服务.
- 请求视图和 writer 在本次 `handle()` 内有效.响应回调在返回前复制数据,宿主拥有 `HandlerResult`.插件可并发处理请求,其可变实例状态由插件同步.
- writer 接受 200 至 599 的最终状态码.正文可按字节追加至 64 KiB,包括 NUL.附加头字段上限为 64 条,总计 16 KiB,包含各行分隔符.Content-Type 通过专用回调设置,上限为 1024 字节.字段名和字段值在收集时校验.
- `addHeader()` 保留重复 Set-Cookie.Content-Length、Connection、Transfer-Encoding 等传输字段由宿主生成或管理.正文与逻辑文件路径二选一,文件路径以 / 开头,上限 4096 字节,由宿主相对于 documentRoot 打开.
- HEAD 由宿主省略正文并保留适用的长度信息.204、205 和 304 只接受无正文的业务结果. [HTTP 正文长度规则](https://www.rfc-editor.org/rfc/rfc9112.html#section-6.3)
- 生成 404 等业务响应时 `handle()` 返回 `TINYWEB_OK`.如果 `handle()` 或任一 writer 回调失败,宿主丢弃部分结果并返回 500.未设置状态时默认为 200,文本默认为 `text/plain; charset=utf-8`,文件根据后缀选择类型.
- 最后一个模块共享引用释放时,Module 先调用 destroy 销毁实例,再 dlclose 释放库句柄.

dlclose 释放一次加载引用,不保证所有共享库立即从地址空间移除.当前关闭线程、连接和 SSL 的协调问题仍按原计划单独处理.

## 宿主服务

插件通过 `hostservices_api.h` 中的名字和版本查询服务.在 `create()` 中查找并校验函数表的 `apiVersion` 和 `structSize`,再把只读指针保存在插件实例中.服务表覆盖实例生命周期.`TinywebPluginApi` 仍为 ABI v2,使用新服务的插件需要在提供对应版本的宿主上运行.

| 服务 | 版本 | 功能 |
| --- | --- | --- |
| `tinyweb.log` | 1 | `write(level, message)` 使用宿主日志阈值、路径和队列 |
| `tinyweb.db` | 1 | `query`、`execute` 执行预处理语句,`begin`、`commit`、`rollback` 管理事务 |

日志支持 DEBUG、INFO、WARN 和 ERROR.消息按长度读取,上限 4 KiB,一个调用提交一条文本记录.宿主数据库错误日志记录操作名和错误码,插件自行决定业务日志内容.

数据库调用只在 `handle()` 内同步使用该请求的 `hostContext`.第一次数据库调用借用现有连接池中的一个连接,同一请求内的后续语句和事务继续使用它.池空时返回 `TINYWEB_DB_UNAVAILABLE`.重复键返回 `TINYWEB_DB_DUPLICATE_KEY`,其他失败返回 `TINYWEB_ERROR`.

- 参数支持 NULL、有符号与无符号 64 位整数、有限 double、文本和二进制.每条 SQL 上限 64 KiB、256 个参数,文本与二进制参数累计最多 4 MiB.
- `query()` 通过回调逐行读取一个结果集,每次查询最多 64 列、1024 行及 4 MiB 字段数据.列按 SQL 顺序返回,数字等类型由 MySQL 转成字节文本,二进制值按原始长度读取.`isNull` 区分 SQL NULL 和长度为零的值.插件需要保留数据时应在回调内复制.回调返回非零终止查询,查询失败时调用方应丢弃已收集的行.
- `execute()` 用于无结果集的语句,成功返回受影响行数和插入 ID,失败时输出清零.参数绑定和语句释放由宿主处理.语句应当是 MySQL 支持预处理的单条 SQL. [MySQL 预处理语句](https://dev.mysql.com/doc/refman/8.4/en/sql-prepared-statements.html)
- 在行回调中再次使用同一请求的数据库服务会返回失败.事务中的调用失败后须回滚,同一请求一次只持有一个事务.请求结束时回滚遗漏的事务并拒绝未结束事务生成的成功响应.事务内使用可回滚的业务数据语句. [MySQL 隐式提交规则](https://dev.mysql.com/doc/refman/8.4/en/implicit-commit.html)
- 归还连接前重置会话并恢复连接池配置的数据库.重置或清理失败时关闭连接,池的空闲容量会相应减少. [MySQL 会话重置](https://dev.mysql.com/doc/c-api/8.4/en/mysql-reset-connection.html)

## extern "C" 与导出属性

`extern "C"` 指定 C 语言链接约定.在当前 Linux/GCC 环境下,入口使用固定名字 `tinyweb_plugin_get_api`,便于 dlsym 查找,避免 C++ 名字编码带来的变化.函数体仍可使用 C++ 的 string、new 等能力.它不自动统一 C++ 类型布局或内存归属.语言链接规则见 [C++ 工作草案](https://eel.is/c++draft/dcl.link).

`__attribute__((visibility("default")))` 是 GCC 的符号可见性属性.在使用 `-fvisibility=hidden` 构建时,它显式保留入口的外部可见性.详见 [GCC 代码生成选项](https://gcc.gnu.org/onlinedocs/gcc/Code-Gen-Options.html).

两者分别控制入口的链接方式和可见性.Create、Handle、Destroy 位于匿名命名空间,不单独导出名字;主程序通过函数表中的地址调用它们.

## 编译选项

在项目根目录首次构建一个尚未加载的版本:

```bash
g++ -std=c++23 -O2 -Wall -Wextra -fPIC -shared -fvisibility=hidden \
    -Icode/plugin -DTINYWEB_BUSINESS_VERSION='"v3"' plugins/business.cpp -o plugins/business.v3.so
```

| 选项 | 含义 |
| --- | --- |
| `g++` | 使用 GCC 的 C++ 编译驱动,链接 C++ 标准库 |
| `-std=c++23` | 选择 C++23 语言标准 |
| `-O2` | 启用二级优化 |
| `-Wall` | 开启一组常见警告,不代表全部警告 |
| `-Wextra` | 开启另一组额外警告 |
| `-fPIC` | 生成适用于共享库的位置无关代码 |
| `-shared` | 链接为共享库 |
| `-fvisibility=hidden` | 默认隐藏符号,按声明显式导出入口 |
| `-Icode/plugin` | 将该目录加入头文件查找路径 |
| `-o plugins/business.v3.so` | 指定输出文件 |

对应文档:[语言标准](https://gcc.gnu.org/onlinedocs/gcc/C-Dialect-Options.html)、[优化](https://gcc.gnu.org/onlinedocs/gcc/Optimize-Options.html)、[警告](https://gcc.gnu.org/onlinedocs/gcc/Warning-Options.html)、[代码生成](https://gcc.gnu.org/onlinedocs/gcc/Code-Gen-Options.html)、[链接](https://gcc.gnu.org/onlinedocs/gcc/Link-Options.html)、[头文件目录](https://gcc.gnu.org/onlinedocs/gcc/Directory-Options.html).

加载程序额外链接 `-ldl`,使用 dlopen/dlsym/dlclose.测试中的 `-pthread` 用于并发调用验证,`-g` 保留调试信息.后续修改插件时生成新的版本文件,不直接编译覆盖仍被加载的 `.so`.

## 验证

根目录执行 `make plugin-test`,或进入 [test/](test/readme.md) 执行 `make test`.当前包含 36 项模块回归、14 项管理器及重载线程检查,并运行独立加载程序.请求响应链路由 `make http-test` 中的实际共享库测试覆盖.
