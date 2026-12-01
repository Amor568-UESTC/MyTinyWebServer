#include "../code/business/application.h"
#include "../code/business/common/bytesview.h"

#include <string_view>

using namespace std;

#ifndef TINYWEB_BUSINESS_VERSION
#define TINYWEB_BUSINESS_VERSION "v1"
#endif

namespace {

template<class Service>
const Service* GetService(const TinywebHostApi& host, string_view name, uint32_t version) {
    const void* table = nullptr;
    if (host.getService(host.user, Business::ToBytes(name), version, &table) != TINYWEB_OK || table == nullptr) {
        return nullptr;
    }
    const auto* service = static_cast<const Service*>(table);
    if (service->apiVersion != version || service->structSize != sizeof(Service)) {
        return nullptr;
    }
    return service;
}

bool IsValidView(TinywebBytesView value) noexcept {
    return value.data != nullptr || value.size == 0;
}

int WriteResponse(const TinywebResponseWriter& writer, const Business::Response& response) {
    if (writer.setStatus == nullptr || writer.setStatus(writer.user, response.status) != TINYWEB_OK) {
        return TINYWEB_ERROR;
    }
    for (const auto& [name, value] : response.headers) {
        if (writer.addHeader == nullptr ||
            writer.addHeader(writer.user, Business::ToBytes(name), Business::ToBytes(value)) != TINYWEB_OK) {
            return TINYWEB_ERROR;
        }
    }
    if (response.kind == Business::Response::Kind::File) {
        if (writer.setFile == nullptr) {
            return TINYWEB_ERROR;
        }
        return writer.setFile(writer.user, Business::ToBytes(response.content));
    }
    if (writer.setContentType == nullptr || writer.append == nullptr ||
        writer.setContentType(writer.user, Business::ToBytes("text/plain; charset=utf-8")) != TINYWEB_OK) {
        return TINYWEB_ERROR;
    }
    //响应回调返回前复制数据,视图无需跨请求保存
    return writer.append(writer.user, response.content.data(), response.content.size());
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
        const auto* log = GetService<TinywebLogApi>(*host, TINYWEB_LOG_SERVICE_NAME, TINYWEB_LOG_SERVICE_VERSION);
        const auto* db = GetService<TinywebDbApi>(*host, TINYWEB_DB_SERVICE_NAME, TINYWEB_DB_SERVICE_VERSION);
        if (log == nullptr || log->write == nullptr || db == nullptr || db->query == nullptr || db->execute == nullptr) {
            return TINYWEB_ERROR;
        }
        //服务表由宿主持有,有效期覆盖插件实例
        *instance = new Business::Application(*db, *log, TINYWEB_BUSINESS_VERSION);
        return TINYWEB_OK;
    } catch (...) {
        return TINYWEB_ERROR;
    }
}

int Handle(void* instance, const TinywebRequestView* request, const TinywebResponseWriter* writer) noexcept {
    try {
        if (instance == nullptr || request == nullptr ||
            request->method.data == nullptr || request->method.size == 0 ||
            !IsValidView(request->path) || !IsValidView(request->body) ||
            (request->headerCount != 0 && request->headers == nullptr) || writer == nullptr) {
            return TINYWEB_ERROR;
        }
        for (size_t i = 0; i < request->headerCount; ++i) {
            const auto& header = request->headers[i];
            if (!IsValidView(header.name) || !IsValidView(header.value)) {
                return TINYWEB_ERROR;
            }
        }

        const auto& application = *static_cast<const Business::Application*>(instance);
        return WriteResponse(*writer, application.Handle(*request));
    } catch (...) {
        return TINYWEB_ERROR;
    }
}

void Destroy(void* instance) noexcept {
    delete static_cast<Business::Application*>(instance);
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
