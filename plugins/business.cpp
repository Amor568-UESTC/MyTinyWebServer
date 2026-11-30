#include "plugin_api.h"

#include <string>
#include <string_view>

using namespace std;

#ifndef TINYWEB_BUSINESS_VERSION
#define TINYWEB_BUSINESS_VERSION "v1"
#endif

namespace {

//最小演示业务,后续复杂逻辑交给独立的Handler或Service
struct BusinessState {
    const TinywebHostApi* host = nullptr;
    const string version = "TinyWebServer " TINYWEB_BUSINESS_VERSION "\n";
};

TinywebBytesView View(string_view value) noexcept {
    return {value.data(), value.size()};
}

int WriteText(const TinywebResponseWriter& writer, uint32_t status, string_view body) {
    if (writer.setStatus(writer.user, status) != TINYWEB_OK ||
        writer.setContentType(writer.user, View("text/plain; charset=utf-8")) != TINYWEB_OK) {
        return TINYWEB_ERROR;
    }
    //append在返回前复制正文,插件不把内部字符串的所有权交出去
    return writer.append(writer.user, body.data(), body.size());
}

int Create(const TinywebHostApi* host, void** instance) noexcept {
    if (instance == nullptr) {
        return TINYWEB_ERROR;
    }
    *instance = nullptr;
    if (host == nullptr || host->apiVersion != TINYWEB_HOST_API_VERSION ||
        host->structSize != sizeof(TinywebHostApi) || host->getService == nullptr) {
        return TINYWEB_ERROR;
    }
    try {
        //借用宿主服务表,宿主保证其有效期覆盖本实例
        *instance = new BusinessState{host};
        return TINYWEB_OK;
    } catch (...) {
        return TINYWEB_ERROR;
    }
}

int Handle(void* instance, const TinywebRequestView* request, const TinywebResponseWriter* writer) noexcept {
    try {
        if (instance == nullptr || request == nullptr ||
            request->method.data == nullptr || request->method.size == 0 ||
            request->path.data == nullptr || request->path.size == 0 ||
            writer == nullptr || writer->setStatus == nullptr ||
            writer->setContentType == nullptr || writer->append == nullptr) {
            return TINYWEB_ERROR;
        }

        //视图不要求以NUL结尾,按主程序给定的字节数匹配
        const string_view method(request->method.data, request->method.size);
        const string_view path(request->path.data, request->path.size);
        if (path != "/api/version") {
            return WriteText(*writer, 404, "Not Found\n");
        }
        if (method != "GET" && method != "HEAD") {
            if (writer->addHeader == nullptr ||
                writer->addHeader(writer->user, View("Allow"), View("GET, HEAD")) != TINYWEB_OK) {
                return TINYWEB_ERROR;
            }
            return WriteText(*writer, 405, "Method Not Allowed\n");
        }

        const auto& state = *static_cast<const BusinessState*>(instance);
        //HEAD仍描述与GET相同的正文,宿主负责在网络输出时省略正文
        return WriteText(*writer, 200, state.version);
    } catch (...) {
        return TINYWEB_ERROR;
    }
}

void Destroy(void* instance) noexcept {
    delete static_cast<BusinessState*>(instance);
}

} //namespace

//函数表在模块加载期间保持有效,只导出这个固定入口
extern "C" __attribute__((visibility("default")))
const TinywebPluginApi* tinyweb_plugin_get_api(void) {
    static const TinywebPluginApi api = {
        TINYWEB_PLUGIN_ABI_VERSION,
        sizeof(TinywebPluginApi),
        Create,
        Handle,
        Destroy
    };
    return &api;
}
