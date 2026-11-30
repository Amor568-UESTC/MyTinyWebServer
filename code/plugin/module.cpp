#include "module.h"

#include <algorithm>
#include <dlfcn.h>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "../http/httprequest.h"

using namespace std;

namespace {

int GetService(void*, TinywebBytesView, uint32_t, const void** service) noexcept {
    if (service == nullptr) {
        return TINYWEB_ERROR;
    }
    *service = nullptr;
    return TINYWEB_UNSUPPORTED;
}

constexpr size_t maxBodySize = 64 * 1024;
constexpr size_t maxHeaderCount = 64;
constexpr size_t maxHeaderBytes = 16 * 1024;
constexpr size_t maxContentTypeSize = 1024;
constexpr size_t maxFilePathSize = 4096;

struct ResponseBuffer {
    HandlerResult result;
    size_t headerBytes = 0;
    bool failed = false;
};

TinywebBytesView View(string_view value) noexcept {
    return {value.data(), value.size()};
}

//所有响应回调共用失败标记,分配异常也不能越过ABI
int UpdateResponse(void* user, auto update) noexcept {
    if (user == nullptr) {
        return TINYWEB_ERROR;
    }
    auto& buffer = *static_cast<ResponseBuffer*>(user);
    if (buffer.failed) {
        return TINYWEB_ERROR;
    }
    try {
        if (update(buffer)) {
            return TINYWEB_OK;
        }
    } catch (...) {
        //收集失败,由Handle统一生成错误
    }
    buffer.failed = true;
    return TINYWEB_ERROR;
}

bool IsValidFieldValue(string_view value, bool allowTab = false) {
    return ranges::none_of(value, [allowTab](unsigned char c) {
        return (c < 0x20 && !(allowTab && c == '\t')) || c == 0x7f;
    });
}

bool IsValidHeaderName(string_view name) {
    return ranges::all_of(name, [](char c) {
        constexpr string_view symbols = "!#$%&'*+-.^_\x60|~";
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || symbols.find(c) != string_view::npos;
    });
}

bool IsHostHeader(string_view name) {
    constexpr string_view reserved[] = {
        "connection", "content-length", "content-type", "keep-alive",
        "proxy-connection", "te", "trailer", "transfer-encoding", "upgrade"
    };
    return ranges::any_of(reserved, [name](string_view field) {
        return ranges::equal(name, field, [](char c, char lower) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
            return c == lower;
        });
    });
}

int SetStatus(void* user, uint32_t status) noexcept {
    return UpdateResponse(user, [status](ResponseBuffer& buffer) {
        if (status < 200 || status > 599) {
            return false;
        }
        buffer.result.status = static_cast<int>(status);
        return true;
    });
}

int SetContentType(void* user, TinywebBytesView contentType) noexcept {
    return UpdateResponse(user, [contentType](ResponseBuffer& buffer) {
        if (contentType.data == nullptr || contentType.size == 0 || contentType.size > maxContentTypeSize) {
            return false;
        }
        const string_view value(contentType.data, contentType.size);
        if (!IsValidFieldValue(value)) {
            return false;
        }
        buffer.result.contentType = value;
        return true;
    });
}

int AddHeader(void* user, TinywebBytesView name, TinywebBytesView value) noexcept {
    return UpdateResponse(user, [name, value](ResponseBuffer& buffer) {
        if (name.data == nullptr || name.size == 0 || name.size > maxHeaderBytes ||
            (value.data == nullptr && value.size != 0) || value.size > maxHeaderBytes ||
            buffer.result.headers.size() >= maxHeaderCount) {
            return false;
        }
        const size_t bytes = name.size + value.size + 4; //": "和CRLF
        const string_view fieldName(name.data, name.size);
        const string_view fieldValue = value.size == 0 ? string_view{} : string_view(value.data, value.size);
        if (bytes > maxHeaderBytes - buffer.headerBytes || !IsValidHeaderName(fieldName) ||
            IsHostHeader(fieldName) || !IsValidFieldValue(fieldValue, true)) {
            return false;
        }
        buffer.result.headers.push_back({string(fieldName), string(fieldValue)});
        buffer.headerBytes += bytes;
        return true;
    });
}

int Append(void* user, const char* data, size_t size) noexcept {
    return UpdateResponse(user, [data, size](ResponseBuffer& buffer) {
        if (size == 0) {
            return true;
        }
        if (data == nullptr || buffer.result.kind == HandlerResult::Kind::File ||
            size > maxBodySize - buffer.result.body.size()) {
            return false;
        }
        buffer.result.body.append(data, size);
        return true;
    });
}

int SetFile(void* user, TinywebBytesView path) noexcept {
    return UpdateResponse(user, [path](ResponseBuffer& buffer) {
        if (path.data == nullptr || path.size == 0 || path.size > maxFilePathSize ||
            !buffer.result.body.empty()) {
            return false;
        }
        const string_view value(path.data, path.size);
        if (value.front() != '/' || !IsValidFieldValue(value)) {
            return false;
        }
        buffer.result.path = value;
        buffer.result.kind = HandlerResult::Kind::File;
        return true;
    });
}

} //namespace

Module::Module() : hostApi_{TINYWEB_HOST_API_VERSION, sizeof(TinywebHostApi), nullptr, GetService} {}

shared_ptr<Module> Module::Load(const string& path) {
    if (path.empty() || path.find('\0') != string::npos) {
        throw invalid_argument("Plugin path must be nonempty and contain no NUL");
    }

    //先建立资源持有者,后续任一步失败都会经析构函数回收
    auto module = shared_ptr<Module>(new Module);
    module->handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (module->handle_ == nullptr) {
        const char* error = dlerror();
        throw runtime_error("dlopen failed: " + string(error == nullptr ? "unknown error" : error));
    }

    dlerror();
    void* symbol = dlsym(module->handle_, "tinyweb_plugin_get_api");
    const char* error = dlerror();
    if (error != nullptr) {
        throw runtime_error("dlsym failed: " + string(error));
    }
    if (symbol == nullptr) {
        throw runtime_error("Plugin entry is null");
    }

    //Linux/POSIX允许把dlsym返回的地址转换为对应的函数指针
    using GetApi = const TinywebPluginApi* (*)(void);
    const auto getApi = reinterpret_cast<GetApi>(symbol);
    module->api_ = getApi();
    if (module->api_ == nullptr) {
        throw runtime_error("Plugin API is null");
    }
    if (module->api_->abiVersion != TINYWEB_PLUGIN_ABI_VERSION ||
        module->api_->structSize != sizeof(TinywebPluginApi)) {
        throw runtime_error("Plugin ABI version or structure size mismatch");
    }
    if (module->api_->create == nullptr || module->api_->handle == nullptr ||
        module->api_->destroy == nullptr) {
        throw runtime_error("Plugin API has missing functions");
    }

    const int result = module->api_->create(&module->hostApi_, &module->instance_);
    if (result != TINYWEB_OK || module->instance_ == nullptr) {
        throw runtime_error("Plugin create failed");
    }
    return module;
}

Module::~Module() {
    //destroy和函数表都在库内,必须先销毁实例再关闭库句柄
    if (instance_ != nullptr) {
        api_->destroy(instance_);
    }
    if (handle_ != nullptr) {
        dlclose(handle_);
    }
}

HandlerResult Module::Handle(const HttpRequest& request) const {
    vector<TinywebHeaderView> headers;
    headers.reserve(request.headers().size());
    for (const auto& [name, value] : request.headers()) {
        headers.push_back({View(name), View(value)});
    }
    const TinywebRequestView view = {
        .method = View(request.method()),
        .target = View(request.target()),
        .path = View(request.path()),
        .query = View(request.query()),
        .headers = headers.data(),
        .headerCount = headers.size(),
        .body = View(request.body()),
        .hostContext = nullptr
    };

    ResponseBuffer buffer;
    buffer.result.kind = HandlerResult::Kind::Text;
    const TinywebResponseWriter writer = {&buffer, SetStatus, SetContentType, AddHeader, Append, SetFile};
    const int result = api_->handle(instance_, &view, &writer);
    if (result != TINYWEB_OK || buffer.failed) {
        throw runtime_error("Plugin handle failed");
    }
    if (IsBodylessStatus(buffer.result.status) &&
        (buffer.result.kind == HandlerResult::Kind::File || !buffer.result.body.empty())) {
        throw runtime_error("Plugin response status does not allow a body");
    }
    if (buffer.result.kind == HandlerResult::Kind::Text && buffer.result.contentType.empty() &&
        !IsBodylessStatus(buffer.result.status)) {
        buffer.result.contentType = HandlerResult::defaultContentType;
    }
    return move(buffer.result);
}
