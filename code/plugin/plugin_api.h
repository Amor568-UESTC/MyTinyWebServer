#pragma once

#include <stddef.h>
#include <stdint.h>

//接口布局或调用约定变化时升级,与业务版本号独立
#define TINYWEB_PLUGIN_ABI_VERSION 2u

//宿主服务入口独立版本,具体服务按各自版本查询
#define TINYWEB_HOST_API_VERSION 1u

#define TINYWEB_FILE_PATH_MAX 4096u

enum {
    TINYWEB_OK = 0,
    TINYWEB_ERROR = -1,
    TINYWEB_UNSUPPORTED = -2,
};

#ifdef __cplusplus
extern "C" {
#endif

//长度按字节计,不含结尾NUL.size为0时data可以为空
typedef struct {
    const char* data;
    size_t size;
} TinywebBytesView;

//请求头使用两个视图表示
typedef struct {
    TinywebBytesView name;
    TinywebBytesView value;
} TinywebHeaderView;

//视图由宿主持有,仅在本次handle调用期间有效
typedef struct {
    TinywebBytesView method;
    TinywebBytesView target;
    TinywebBytesView path;
    TinywebBytesView query;

    const TinywebHeaderView* headers;
    size_t headerCount;

    TinywebBytesView body;
    //请求级不透明上下文,仅在本次handle中传给宿主服务
    void* hostContext;
} TinywebRequestView;

//回调只收集响应,在返回前复制数据.writer和user仅在本次handle调用期间有效
//TINYWEB_OK表示收集成功,任一回调失败则宿主丢弃本次结果
typedef struct {
    void* user;

    //设置http状态码
    int (*setStatus)(void* user, uint32_t status);
    //设置正文类型
    int (*setContentType)(void* user, TinywebBytesView contentType);
    //添加响应头
    int (*addHeader)(void* user, TinywebBytesView name, TinywebBytesView value);
    //将正文内容复制到宿主缓冲区
    int (*append)(void* user, const char* data, size_t size);
    //选择资源目录内的逻辑路径,长度上限为TINYWEB_FILE_PATH_MAX,与非空append互斥
    int (*setFile)(void* user, TinywebBytesView path);
} TinywebResponseWriter;

//服务表和user由宿主持有,有效期覆盖实例的destroy
typedef struct {
    uint32_t apiVersion;
    uint32_t structSize;
    void* user;

    //成功输出只读服务表,有效期覆盖实例的destroy
    //不支持的服务返回TINYWEB_UNSUPPORTED并输出空指针
    int (*getService)(void* user, TinywebBytesView name, uint32_t version, const void** service);
} TinywebHostApi;

//主程序与插件使用兼容的目标平台和ABI,接口函数不向外抛出异常
typedef struct {
    uint32_t abiVersion;
    //当前要求与sizeof(TinywebPluginApi)精确相等
    uint32_t structSize;

    //0表示成功并输出非空实例,失败时自行清理并输出空指针
    int (*create)(const TinywebHostApi* host, void** instance);

    //0表示成功生成响应,业务错误由HTTP状态表示,非0表示调用失败
    //并发调用时实例只读或由插件同步
    int (*handle)(void* instance, const TinywebRequestView* request, const TinywebResponseWriter* writer);

    //由创建实例的插件销毁,必须在关闭库句柄之前调用
    void (*destroy)(void* instance);
} TinywebPluginApi;

//固定导出入口,返回的函数表在模块加载期间有效
__attribute__((visibility("default")))
const TinywebPluginApi* tinyweb_plugin_get_api(void);

#ifdef __cplusplus
}
#endif
