# 业务插件测试

在项目根目录执行 `make business-test`,或在本目录执行 `make test`.默认生成 `businessTest` 和 `business-test.so`,可通过 `BIN_DIR` 指定输出目录.`make clean` 清理这两个产物.

13 项检查通过 `dlopen` 加载完整业务插件,使用测试日志和数据库函数表.覆盖服务发现与版本检查、页面别名、版本接口、表单字节解码、参数绑定、登录结果、注册的先查后写顺序、重复用户、数据库失败以及日志内容.测试无需运行中的服务器、数据库账户或证书.

真实宿主加载和响应序列化由 `make plugin-test` 与 `make http-test` 覆盖,后者验证同一 keep-alive 连接切换到新版后使用新的页面路由.
