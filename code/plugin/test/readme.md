# 插件加载测试

最近同步于2026-12-01.

在本目录执行:

```bash
make
make test
make clean
```

项目根目录可以执行 `make plugin-test`.默认在本目录生成 moduleTest、pluginmanagerTest、pluginSmoke、hostservicesTest 和 fixtures/.可通过 BIN_DIR 指定输出目录.

## 验证范围

moduleTest 包含 36 项回归.

- 从真实 business.cpp 编译共享库,加载并取得正文,模块释放后正文仍可使用.
- 空路径、含 NUL 路径、文件缺失、入口缺失、空函数表、ABI 与大小不匹配、必需函数缺失.
- create 失败、成功却没有实例、错误地返回非空半成品时的回收.
- handle 失败、正文超限、无效正文参数,以及插件忽略回调失败时仍拒绝结果.
- 空正文、含 NUL 正文、多次 append、正好 64KiB 的累计正文.
- 最后一个共享引用释放前模块保持可用,实例销毁发生在库关闭前.
- 未匹配路径返回交给宿主查找的逻辑文件,4 个线程共 400 次调用使用独立响应缓冲区.
- 拒绝非法状态、字段名和字段值、保留头字段、超量响应头、无效逻辑路径、正文与文件混用以及带正文的 204.

fixture.cpp 使用编译参数构建不同失败桩库,不替换主程序中的 dlopen/dlsym.桩库记录 C(create)、D(destroy)、U(库卸载回调),验证失败路径与释放顺序.桩库使用 `-fno-gnu-unique` 保持卸载可观察;这个测试不承诺任意业务库都在 dlclose 后立即解除映射.

fixtures/business.so 使用与发布构建一致的业务源码清单,包括 plugins/business.cpp 和 code/business 中的各模块.测试产物放在独立输出目录.

pluginmanagerTest 包含 14 项检查:初始空状态、版本切换与旧快照、五类加载失败保留当前模块、在途调用延迟销毁、初始化阻塞时原版本可用、并发请求与重载、空回调拒绝、回调失败后继续运行、忙碌期间任务合并和析构等待活动回调.

blockingfixture.cpp 的额外测试入口安装主程序控制的阻塞点,不改变正式插件 ABI.测试线程在 create 或 handle 中等待条件变量,从而确定性验证发布时机和旧实例的有效期;没有依赖短暂睡眠来假设旧请求正在执行.

hostservicesTest 通过 Module 加载真实 hostServices.so,使用可控的 MySQL 客户端函数桩.22 个场景覆盖服务查找、日志阈值和消息长度、不同类型参数、结果行、回调中断、提交与回滚,以及语句或连接清理失败.测试核对返回值、SQL 调用顺序与资源计数,可以在独立进程中运行单个场景.

## 独立加载程序

在项目根目录执行,可检查自己已经编译的业务插件:

```bash
./code/plugin/test/pluginSmoke ./plugins/business.v3.so
```

成功打印对应的业务版本文本,失败时向 stderr 输出原因并返回 1.该程序解析 GET /api/version,调用插件并释放 Module,再输出宿主持有的正文.
