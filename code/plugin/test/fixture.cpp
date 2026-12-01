#include "../plugin_api.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string_view>

using namespace std;

namespace {

enum class FixtureMode {
    valid, nullApi, badAbi, badSize, missingCreate, missingHandle, missingDestroy,
    createFailure, nullInstance, partialCreateFailure, handleFailure,
    oversizedBody, ignoredAppendFailure, invalidBody, ignoredInvalidBody,
    emptyBody, binaryBody, exactLimit, chunkedBody, versionTwo,
    httpExchange, fileResponse, bodylessResponse, invalidResponse
};

#ifndef FIXTURE_MODE
#define FIXTURE_MODE FixtureMode::valid
#endif

constexpr FixtureMode mode = FIXTURE_MODE;

void Trace(char event) noexcept {
    const char* path = getenv("TINYWEB_PLUGIN_TEST_TRACE");
    if (path == nullptr) {
        return;
    }
    FILE* file = fopen(path, "ab");
    if (file != nullptr) {
        fputc(event, file);
        fclose(file);
    }
}

struct FixtureState {
    const TinywebHostApi* host;
};

//跟踪最后一次dlclose触发的清理
__attribute__((destructor)) void OnUnload() {
    Trace('U');
}

[[maybe_unused]] int Create(const TinywebHostApi* host, void** instance) noexcept {
    *instance = nullptr;
    Trace('C');
    if (mode == FixtureMode::createFailure) {
        return -1;
    }
    if (mode == FixtureMode::nullInstance) {
        return 0;
    }
    *instance = new (nothrow) FixtureState{host};
    if (*instance == nullptr) {
        return -1;
    }
    if (mode == FixtureMode::partialCreateFailure) {
        return -1;
    }
    return 0;
}

TinywebBytesView Bytes(string_view text) {
    return {text.data(), text.size()};
}

string_view View(TinywebBytesView bytes) {
    if (bytes.size == 0) {
        return {};
    }
    return {bytes.data, bytes.size};
}

int HttpExchange(const FixtureState& state, const TinywebRequestView& request,
                 const TinywebResponseWriter& writer) {
    if (View(request.method) != "POST" || View(request.target) != "/api/version?tag=a%20b?tail" ||
        View(request.path) != "/api/version" || View(request.query) != "tag=a%20b?tail" ||
        request.headerCount != 4 || request.headers == nullptr || request.hostContext == nullptr) {
        return TINYWEB_ERROR;
    }
    const auto* headers = request.headers;
    if (View(headers[0].name) != "content-type" || View(headers[0].value) != "application/octet-stream" ||
        View(headers[1].name) != "x-label" || View(headers[1].value) != "first" ||
        View(headers[2].name) != "x-label" || View(headers[2].value) != "second" ||
        View(headers[3].name) != "content-length" || View(headers[3].value) != "3") {
        return TINYWEB_ERROR;
    }

    //在create返回后验证宿主表仍可调用,并检查缺失服务的输出
    const auto* host = state.host;
    const void* service = host;
    if (host == nullptr || host->apiVersion != TINYWEB_HOST_API_VERSION ||
        host->structSize != sizeof(TinywebHostApi) || host->getService == nullptr ||
        host->getService(host->user, Bytes("test.unavailable"), 1, &service) != TINYWEB_UNSUPPORTED ||
        service != nullptr) {
        return TINYWEB_ERROR;
    }
    if (writer.setStatus(writer.user, 201) != TINYWEB_OK ||
        writer.setContentType(writer.user, Bytes("application/octet-stream")) != TINYWEB_OK ||
        writer.addHeader(writer.user, Bytes("Set-Cookie"), Bytes("first=1; Path=/")) != TINYWEB_OK ||
        writer.addHeader(writer.user, Bytes("Set-Cookie"), Bytes("second=2; Path=/")) != TINYWEB_OK) {
        return TINYWEB_ERROR;
    }
    return writer.append(writer.user, request.body.data, request.body.size);
}

int InvalidResponse(string_view query, const TinywebResponseWriter& writer) {
    if (writer.setStatus(writer.user, 201) != TINYWEB_OK ||
        writer.addHeader(writer.user, Bytes("X-Partial"), Bytes("fixture")) != TINYWEB_OK) {
        return TINYWEB_ERROR;
    }
    //模拟忽略回调错误,宿主仍应拒绝这份部分响应
    if (query == "status") {
        writer.setStatus(writer.user, 101);
    } else if (query == "name") {
        writer.addHeader(writer.user, Bytes("Invalid Field"), Bytes("value"));
    } else if (query == "value") {
        writer.addHeader(writer.user, Bytes("X-Test"), Bytes(string_view("a\0b", 3)));
    } else if (query == "managed") {
        writer.addHeader(writer.user, Bytes("CoNtEnT-LeNgTh"), Bytes("3"));
    } else if (query == "relative-file") {
        writer.setFile(writer.user, Bytes("index.html"));
    } else if (query == "file-then-body") {
        writer.setFile(writer.user, Bytes("/index.html"));
        writer.append(writer.user, "partial", 7);
    } else if (query == "body-then-file") {
        writer.append(writer.user, "partial", 7);
        writer.setFile(writer.user, Bytes("/index.html"));
    } else if (query == "count") {
        for (int i = 0; i < 64; ++i) {
            writer.addHeader(writer.user, Bytes("Set-Cookie"), Bytes("test=1; Path=/"));
        }
    } else if (query == "bytes") {
        char value[16 * 1024];
        memset(value, 'x', sizeof(value));
        writer.addHeader(writer.user, Bytes("X-Large"), {value, sizeof(value)});
    } else if (query == "bodyless") {
        writer.setStatus(writer.user, 204);
        writer.append(writer.user, "partial", 7);
    } else {
        return TINYWEB_ERROR;
    }
    return TINYWEB_OK;
}

[[maybe_unused]] int Handle(void* instance, const TinywebRequestView* request,
                           const TinywebResponseWriter* writer) noexcept {
    if (mode == FixtureMode::httpExchange) {
        return HttpExchange(*static_cast<const FixtureState*>(instance), *request, *writer);
    }
    if (mode == FixtureMode::fileResponse) {
        if (writer->setStatus(writer->user, 404) != TINYWEB_OK ||
            writer->setContentType(writer->user, Bytes("application/octet-stream")) != TINYWEB_OK ||
            writer->addHeader(writer->user, Bytes("X-File"), Bytes("plugin")) != TINYWEB_OK) {
            return TINYWEB_ERROR;
        }
        const auto path = View(request->query) == "missing" ? "/missing-file" : "/index.html";
        return writer->setFile(writer->user, Bytes(path));
    }
    if (mode == FixtureMode::bodylessResponse) {
        uint32_t status = 204;
        if (View(request->query) == "reset") {
            status = 205;
        } else if (View(request->query) == "unchanged") {
            status = 304;
        }
        return writer->setStatus(writer->user, status);
    }
    if (mode == FixtureMode::invalidResponse) {
        return InvalidResponse(View(request->query), *writer);
    }
    if (mode == FixtureMode::handleFailure) {
        return -1;
    }
    if (mode == FixtureMode::oversizedBody || mode == FixtureMode::ignoredAppendFailure) {
        const int result = writer->append(writer->user, "x", 64 * 1024 + 1);
        return mode == FixtureMode::ignoredAppendFailure ? 0 : result;
    }
    if (mode == FixtureMode::invalidBody || mode == FixtureMode::ignoredInvalidBody) {
        const int result = writer->append(writer->user, nullptr, 1);
        return mode == FixtureMode::ignoredInvalidBody ? 0 : result;
    }
    if (mode == FixtureMode::emptyBody) {
        return writer->append(writer->user, nullptr, 0);
    }
    if (mode == FixtureMode::binaryBody) {
        return writer->append(writer->user, "A\0B", 3);
    }
    if (mode == FixtureMode::versionTwo) {
        return writer->append(writer->user, "TinyWebServer v2\n", 17);
    }
    if (mode == FixtureMode::exactLimit) {
        char chunk[1024];
        memset(chunk, 'x', sizeof(chunk));
        for (int i = 0; i < 64; ++i) {
            const int result = writer->append(writer->user, chunk, sizeof(chunk));
            if (result != 0) {
                return result;
            }
        }
        return 0;
    }
    if (mode == FixtureMode::chunkedBody) {
        const int result = writer->append(writer->user, "Tiny", 4);
        if (result != 0) {
            return result;
        }
        return writer->append(writer->user, "WebServer v1\n", 13);
    }
    return writer->append(writer->user, "TinyWebServer v1\n", 17);
}

[[maybe_unused]] void Destroy(void* instance) noexcept {
    Trace('D');
    delete static_cast<FixtureState*>(instance);
}

} //namespace

#ifdef FIXTURE_NO_ENTRY
extern "C" __attribute__((visibility("default")))
int other_entry(void) {
    return 0;
}
#else
extern "C" __attribute__((visibility("default")))
const TinywebPluginApi* tinyweb_plugin_get_api(void) {
    if (mode == FixtureMode::nullApi) {
        return nullptr;
    }
    static const TinywebPluginApi api = {
        TINYWEB_PLUGIN_ABI_VERSION + (mode == FixtureMode::badAbi ? 1u : 0u),
        static_cast<uint32_t>(sizeof(TinywebPluginApi)) - (mode == FixtureMode::badSize ? 1u : 0u),
        mode == FixtureMode::missingCreate ? nullptr : Create,
        mode == FixtureMode::missingHandle ? nullptr : Handle,
        mode == FixtureMode::missingDestroy ? nullptr : Destroy
    };
    return &api;
}
#endif
