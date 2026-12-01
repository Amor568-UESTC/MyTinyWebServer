#include "requesthandler.h"

#include "../http/formurlencoded.h"
#include "../log/log.h"
#include "../plugin/module.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_set>
#include <utility>

using namespace std;

RequestHandler::RequestHandler(shared_ptr<Module> module, UserVerifier verifier)
    : verifier_(verifier), module_(std::move(module)) {
    if (module_ == nullptr && verifier_ == nullptr) {
        throw invalid_argument("User verifier must not be null");
    }
}

HandlerResult RequestHandler::Handle(const HttpRequest& request) const {
    if (module_ == nullptr) {
        return HandleWithoutPlugin_(request);
    }
    try {
        return module_->Handle(request);
    } catch (const exception& error) {
        LOG_ERROR("Plugin request failed: %s", error.what());
        HandlerResult result;
        result.kind = HandlerResult::Kind::Text;
        result.contentType = HandlerResult::defaultContentType;
        result.status = 500;
        result.body = "Internal Server Error\n";
        return result;
    }
}

HandlerResult RequestHandler::HandleWithoutPlugin_(const HttpRequest& request) const {
    HandlerResult result;
    const auto headers = request.headers();
    const auto type = find_if(headers.rbegin(), headers.rend(), [](const HttpHeader& header) {
        return header.name == "content-type";
    });
    const bool isForm = request.method() == "POST" && type != headers.rend() &&
                        FormUrlencoded::IsContentType(type->value);
    FormUrlencoded::Fields fields;
    if (isForm && !FormUrlencoded::Parse(request.body(), fields)) {
        result.status = 400;
        result.path = "/400.html";
        return result;
    }

    if (request.path() == "/api/version") {
        result.kind = HandlerResult::Kind::Text;
        result.contentType = HandlerResult::defaultContentType;
        if (request.method() == "GET" || request.method() == "HEAD") {
            result.body = "TinyWebServer v1\n";
        } else {
            result.status = 405;
            result.headers.push_back({"Allow", "GET, HEAD"});
            result.body = "Method Not Allowed\n";
        }
        return result;
    }

    //页面别名属于路由规则,不修改解析器保存的请求路径
    result.path = request.path();
    static const unordered_set<string> pages = {
        "/index", "/register", "/login", "/welcome", "/video", "/picture"
    };
    if (result.path == "/") {
        result.path = "/index.html";
    } else if (pages.contains(result.path)) {
        result.path += ".html";
    }

    if (isForm && (result.path == "/login.html" || result.path == "/register.html")) {
        const bool isLogin = result.path == "/login.html";
        const bool accepted = verifier_(FormUrlencoded::Get(fields, "username"),
                                        FormUrlencoded::Get(fields, "password"), isLogin);
        result.path = accepted ? "/welcome.html" : "/error.html";
    }
    return result;
}
