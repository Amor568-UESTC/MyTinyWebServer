# 业务插件

F03 将页面别名、版本接口、登录和注册编译进同一个 `business.vN.so`.启用插件后,一次完整请求使用同一份插件快照.

| 位置 | 职责 |
| --- | --- |
| `application.h/.cpp` | 读取请求视图,解释表单,分派版本、页面和用户请求 |
| `page/pagehandler.h/.cpp` | 处理首页、原有页面别名和静态文件逻辑路径 |
| `system/versionhandler.h/.cpp` | 返回 GET/HEAD 版本信息或带 Allow 的 405 响应 |
| `user/userhandler.h/.cpp` | 取出表单字段并选择欢迎页或错误页 |
| `user/userservice.h/.cpp` | 校验字段、判断登录和注册结果,通过宿主记录数据库失败 |
| `user/userrepository.h/.cpp` | 保存参数化 SQL,通过 `tinyweb.db` 查询和写入 |
| `common/businessresponse.h` | 保存插件内部的状态、响应头及文件路径或正文 |
| `../../plugins/business.cpp` | 发现宿主服务、管理实例、用 C ABI 回调提交响应 |

宿主负责 HTTP 消息定界、响应编码、文件访问、MySQL 连接和日志落盘.业务插件收到原始请求正文,对 POST 表单保留原有的百分号解码、重复键和内容类型规则.非法百分号编码返回 400,宿主发送响应后关闭连接.

登录按字节比较密码.注册先查用户名再写入,沿用现有 `user` 表和页面流程.数据库查询或写入失败时选择 `/error.html`,日志记录失败类别.密码哈希、登录会话和数据库唯一约束留到账号功能阶段.

从项目根目录执行 `make -C plugins VERSION=v3`,选择尚未发布的版本标签.本次升级同时替换宿主及其配置指向的业务插件.后续修改本目录的业务代码后,发布新版本并触发热更新即可. [发布及热更新步骤](../../docs/plugin-hot-reload-guide.md)

项目根目录的 `make business-test` 会构建真实插件并使用可控宿主服务验证业务行为. [业务测试说明](test/readme.md)
