# 宿主请求分派

启用插件时,RequestHandler 将每个完整请求交给当前模块快照.调用失败时记录原因并生成通用 HTTP 500.每次分派持有同一个快照,已开始的请求在发布新版后仍可完成.页面路由和数据库规则见 [业务插件](../business/readme.md).

| 文件 | 职责 |
| --- | --- |
| `handlerresult.h` | 业务结果,持有状态码、响应头、正文类型、文件路径或正文 |
| `requesthandler.h/.cpp` | 插件调用与错误转换,保留禁用插件时的内置路由 |
| `userservice.h/.cpp` | 禁用插件时使用 SQL 连接池执行登录注册查询 |

调用流程为 `HttpRequest → RequestHandler → HandlerResult → HttpResponse`.启用插件时,Module 通过 ABI v2 回调填充 HandlerResult,响应数据由宿主的 C++ 对象持有.HttpResponse 根据结果编码文本或打开资源目录内的文件.

## 禁用插件时的内置路由

- `/` 映射到 `/index.html`.
- `/index`、`/login`、`/register`、`/welcome`、`/video`、`/picture` 保留原有 .html 别名.
- POST 表单提交到 `/login`、`/login.html`、`/register`、`/register.html` 时进行验证,成功选择 `/welcome.html`,失败选择 `/error.html`,沿用原页面响应方式.
- `/api/version` 返回内置版本文本,支持 GET 和 HEAD,其他方法返回 405 与 Allow.
- 其他请求交给宿主文件响应路径.查询参数通过独立视图提供给业务.

`/api/version` 的业务逻辑不访问数据库,但服务器启动仍会初始化数据库连接池,正常启动需要有效的数据库配置.

内置模式的 UserService 通过 SqlConnRAII 借还连接,使用预处理语句绑定用户名和密码.测试可通过 RequestHandler 的第二个构造参数替换验证函数.启用插件时,第一个参数接收 HttpConn 从 PluginManager 取得的模块快照,所有业务由该模块处理.

## 回归

项目根目录执行 `make handler-test`,或进入 [test/](test/readme.md) 执行 `make test`.
