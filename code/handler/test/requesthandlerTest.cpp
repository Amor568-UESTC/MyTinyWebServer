#include "../requesthandler.h"
#include "../../plugin/module.h"

#include <functional>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace std;

namespace {
int verificationCalls = 0;
bool accepted = false;
bool login = false;
string user;
string password;

void Require(bool condition, const char* message) {
    if (!condition) {
        throw runtime_error(message);
    }
}

bool Verify(const string& name, const string& secret, bool isLogin) {
    ++verificationCalls;
    user = name;
    password = secret;
    login = isLogin;
    return accepted;
}

HttpRequest Parse(const string& path, const string& method = "GET", const string& body = "",
                  const string& type = "application/x-www-form-urlencoded") {
    HttpRequest request;
    Buffer buffer;
    buffer.Append(method + " " + path + " HTTP/1.1\r\nContent-Type: " + type +
                  "\r\nContent-Length: " + to_string(body.size()) + "\r\n\r\n" + body);
    Require(request.parse(buffer) == HttpRequest::ParseRes::Complete, "request fixture failed to parse");
    return request;
}
}

int main(int argc, char* argv[]) {
    if (argc != 3) {
        cerr << "Usage: requesthandlerTest VERSION_PLUGIN FAILURE_PLUGIN\n";
        return 1;
    }
    int passed = 0;
    int failed = 0;
    const RequestHandler handler(nullptr, Verify);
    const auto run = [&](const string& name, const function<void()>& test) {
        verificationCalls = 0;
        try {
            test();
            ++passed;
            cout << "PASS " << name << '\n';
        } catch (const exception& error) {
            ++failed;
            cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    };
    const vector<pair<string, string>> routes = {
        {"/", "/index.html"}, {"/index", "/index.html"}, {"/login", "/login.html"},
        {"/register", "/register.html"}, {"/welcome", "/welcome.html"}, {"/video", "/video.html"},
        {"/picture", "/picture.html"}, {"/css/style.css", "/css/style.css"},
        {"/missing", "/missing"}, {"/../outside", "/../outside"},
    };
    for (const auto& [path, expected] : routes) {
        run("file route " + path, [&] {
            const auto request = Parse(path);
            const auto result = handler.Handle(request);
            Require(result.kind == HandlerResult::Kind::File && result.path == expected && result.status == 200,
                    "file route changed");
            Require(request.path() == path && verificationCalls == 0, "routing mutated parser data or accessed login");
        });
    }
    run("version endpoint returns owned text without verification", [&] {
        const auto result = handler.Handle(Parse("/api/version"));
        Require(result.kind == HandlerResult::Kind::Text && result.status == 200 && result.path.empty() &&
                result.body == "TinyWebServer v1\n" && result.contentType == "text/plain; charset=utf-8" &&
                verificationCalls == 0, "version response is incorrect");
    });
    for (const string path : {"/login", "/login.html", "/register", "/register.html"}) {
        for (const bool success : {false, true}) {
            run(path + (success ? " success" : " failure"), [&] {
                accepted = success;
                const auto request = Parse(path, "POST", "username=alice&password=a%2Bb");
                Require(verificationCalls == 0, "parsing executed business logic");
                const auto result = handler.Handle(request);
                Require(verificationCalls == 1 && user == "alice" && password == "a+b" &&
                        login == path.starts_with("/login"), "wrong verification arguments");
                Require(result.path == (success ? "/welcome.html" : "/error.html") && request.path() == path,
                        "login result changed the request or selected the wrong page");
            });
        }
    }
    run("non-form POST keeps its static page", [&] {
        const auto result = handler.Handle(Parse("/login", "POST", "{}", "application/json"));
        Require(result.path == "/login.html" && verificationCalls == 0, "non-form POST attempted verification");
    });
    run("unrelated form POST does not verify users", [&] {
        const auto result = handler.Handle(Parse("/submit", "POST", "username=alice&password=secret"));
        Require(result.path == "/submit" && verificationCalls == 0, "unrelated route attempted verification");
    });
    run("malformed legacy form returns 400 without user verification", [&] {
        const auto result = handler.Handle(Parse("/login", "POST", "username=alice&password=%GG"));
        Require(result.status == 400 && result.path == "/400.html" && verificationCalls == 0,
                "malformed form reached user verification");
    });
    run("null verification function is rejected", [] {
        bool rejected = false;
        try {
            RequestHandler invalid(nullptr, nullptr);
        } catch (const invalid_argument&) {
            rejected = true;
        }
        Require(rejected, "null verification function was accepted");
    });
    run("version route calls the injected plugin", [&] {
        const RequestHandler pluginHandler(Module::Load(argv[1]), Verify);
        const auto request = Parse("/api/version");
        const auto result = pluginHandler.Handle(request);
        Require(result.kind == HandlerResult::Kind::Text && result.status == 200 &&
                result.body == "TinyWebServer v2\n" && result.path.empty() &&
                request.path() == "/api/version" && verificationCalls == 0,
                "version route did not use the plugin");
    });
    run("plugin failure produces a public 500 response", [&] {
        const RequestHandler pluginHandler(Module::Load(argv[2]), Verify);
        const auto result = pluginHandler.Handle(Parse("/api/version"));
        Require(result.kind == HandlerResult::Kind::Text && result.status == 500 &&
                result.body == "Internal Server Error\n" && result.path.empty(),
                "plugin failure escaped or returned a successful fallback");
    });
    run("version route passes HEAD and query to the plugin", [&] {
        const RequestHandler pluginHandler(Module::Load(argv[1]), Verify);
        const auto result = pluginHandler.Handle(Parse("/api/version?client=test", "HEAD"));
        Require(result.kind == HandlerResult::Kind::Text && result.status == 200 &&
                result.body == "TinyWebServer v2\n", "HEAD with query missed the version plugin");
    });
    run("all file routes enter the plugin and failures return 500", [&] {
        const RequestHandler pluginHandler(Module::Load(argv[2]), Verify);
        for (const auto& [path, ignored] : routes) {
            const auto result = pluginHandler.Handle(Parse(path));
            Require(result.kind == HandlerResult::Kind::Text && result.status == 500 && result.path.empty(),
                    "file route bypassed the plugin");
        }
    });
    run("failed plugin login and registration never retry against the legacy user service", [&] {
        accepted = true;
        const RequestHandler pluginHandler(Module::Load(argv[2]), Verify);
        for (const string path : {"/login", "/register.html"}) {
            const auto result = pluginHandler.Handle(Parse(path, "POST", "username=alice&password=secret"));
            Require(result.status == 500 && verificationCalls == 0, "failed plugin request ran legacy verification");
        }
    });
    cout << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
