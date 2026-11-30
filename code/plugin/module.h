#pragma once

#include "plugin_api.h"
#include "../handler/handlerresult.h"

#include <memory>
#include <string>

class HttpRequest;

//管理一个已加载的业务插件,不负责运行中的版本切换
class Module {
public:
    //全部校验和初始化成功后才返回,失败时抛异常并回收已取得的资源
    static std::shared_ptr<Module> Load(const std::string& path);
    ~Module();

    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;
    Module(Module&&) = delete;
    Module& operator=(Module&&) = delete;

    //返回主程序持有的响应,调用期间应保留Module的共享引用
    HandlerResult Handle(const HttpRequest& request) const;

private:
    Module();

    const TinywebHostApi hostApi_;
    void* handle_ = nullptr;
    const TinywebPluginApi* api_ = nullptr;
    void* instance_ = nullptr;
};
