# 业务层测试

本目录执行 `make test`,或在项目根目录执行 `make handler-test`.单独 make 只编译,默认生成 `requesthandlerTest` 和 `userserviceTest`,`make clean` 清理这两个程序.可以通过 BIN_DIR 指定其他输出目录.

requesthandlerTest 包含 28 项检查,用替代验证函数检查禁用插件时的页面别名、登录注册参数和结果、请求路径保留、非法表单和版本接口.加载真实测试插件验证各类请求进入插件,调用失败时返回 500,登录和注册没有执行内置验证函数.测试程序链接 MySQL 客户端库以支持宿主服务,运行时不连接数据库.

测试插件从 code/plugin/test/fixture.cpp 独立构建到本目录的 plugin-fixtures/,make test 自动传入文件路径.不修改 plugins/ 下的业务产物.

userserviceTest 包含 14 项模拟数据库检查,覆盖登录成功或失败、注册与重复用户、查询与插入失败、预处理各阶段错误、资源回收,以及引号和 NUL 字节作为参数传递.每个场景独立运行并有超时限制,无需真实数据库.

这些测试不验证真实数据库的字符集、排序规则、权限、账号认证或并发注册唯一性.连接池的其他行为仍由 `make sql-test` 验证,HTTP 解析到文件或文本响应的处理链由 `make http-test` 验证.
