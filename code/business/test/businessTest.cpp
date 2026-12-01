#include "../../plugin/hostservices_api.h"

#include <array>
#include <dlfcn.h>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace std;

namespace {
void Require(bool condition, const char* message) {
    if (!condition) {
        throw runtime_error(message);
    }
}

TinywebBytesView Bytes(string_view view) {
    return {view.data(), view.size()};
}

string Copy(TinywebBytesView view) {
    return view.size == 0 ? string{} : string(view.data, view.size);
}

struct Call {
    bool update;
    string sql;
    vector<string> params;
};

struct Database {
    vector<Call> calls;
    bool found = false;
    int queryResult = TINYWEB_OK;
    int updateResult = TINYWEB_OK;
    uint64_t affectedRows = 1;

    void Record(bool update, TinywebBytesView sql, const TinywebDbParam* params, size_t count) {
        Call call{update, Copy(sql), {}};
        for (size_t i = 0; i < count; ++i) {
            Require(params[i].type == TINYWEB_DB_TEXT, "user field must be a bound text parameter");
            call.params.push_back(Copy(params[i].value.bytes));
        }
        calls.push_back(move(call));
    }
};

int Query(void* context, TinywebBytesView sql, const TinywebDbParam* params, size_t count,
          TinywebDbRowSink sink, void* user) {
    auto& db = *static_cast<Database*>(context);
    db.Record(false, sql, params, count);
    if (db.queryResult == TINYWEB_OK && db.found) {
        const TinywebDbCell value{Bytes("1"), 0};
        return sink(user, &value, 1);
    }
    return db.queryResult;
}

int Execute(void* context, TinywebBytesView sql, const TinywebDbParam* params, size_t count,
            TinywebDbUpdateResult* out) {
    auto& db = *static_cast<Database*>(context);
    db.Record(true, sql, params, count);
    *out = {db.affectedRows, 0};
    return db.updateResult;
}

vector<pair<uint32_t, string>> logMessages;

int Log(uint32_t level, TinywebBytesView message) {
    logMessages.emplace_back(level, Copy(message));
    return TINYWEB_OK;
}

const TinywebDbApi dbApi{
    TINYWEB_DB_SERVICE_VERSION, sizeof(TinywebDbApi), Query, Execute, nullptr, nullptr, nullptr
};
const TinywebLogApi logApi{TINYWEB_LOG_SERVICE_VERSION, sizeof(TinywebLogApi), Log};

struct Services {
    const TinywebDbApi* db = &dbApi;
    const TinywebLogApi* log = &logApi;
};

int GetService(void* user, TinywebBytesView name, uint32_t version, const void** service) {
    const auto& available = *static_cast<const Services*>(user);
    const auto key = Copy(name);
    *service = nullptr;
    if (key == TINYWEB_DB_SERVICE_NAME && version == TINYWEB_DB_SERVICE_VERSION) {
        *service = available.db;
    } else if (key == TINYWEB_LOG_SERVICE_NAME && version == TINYWEB_LOG_SERVICE_VERSION) {
        *service = available.log;
    }
    return *service != nullptr ? TINYWEB_OK : TINYWEB_UNSUPPORTED;
}

struct Result {
    uint32_t status = 0;
    string path;
    string contentType;
    string body;
    vector<pair<string, string>> headers;
};

const array formHeaders = {
    TinywebHeaderView{Bytes("content-type"), Bytes(" Application/X-WWW-Form-Urlencoded\t; charset=UTF-8")}
};

class Plugin {
public:
    Plugin(const TinywebPluginApi& api, const TinywebHostApi& host) : api_(api) {
        Require(api_.create(&host, &instance_) == TINYWEB_OK && instance_ != nullptr, "business create failed");
    }

    ~Plugin() { api_.destroy(instance_); }
    Plugin(const Plugin&) = delete;
    Plugin& operator=(const Plugin&) = delete;

    Result Handle(string_view method, string_view path, string_view body = {},
                  span<const TinywebHeaderView> headers = formHeaders) {
        const TinywebRequestView request{Bytes(method), Bytes(path), Bytes(path), {}, headers.data(),
                                          headers.size(), Bytes(body), &database};
        Result result;
        const TinywebResponseWriter writer = {
            &result,
            [](void* user, uint32_t status) {
                static_cast<Result*>(user)->status = status;
                return static_cast<int>(TINYWEB_OK);
            },
            [](void* user, TinywebBytesView type) {
                static_cast<Result*>(user)->contentType = Copy(type);
                return static_cast<int>(TINYWEB_OK);
            },
            [](void* user, TinywebBytesView key, TinywebBytesView value) {
                static_cast<Result*>(user)->headers.emplace_back(Copy(key), Copy(value));
                return static_cast<int>(TINYWEB_OK);
            },
            [](void* user, const char* data, size_t size) {
                static_cast<Result*>(user)->body.append(data, size);
                return static_cast<int>(TINYWEB_OK);
            },
            [](void* user, TinywebBytesView path) {
                static_cast<Result*>(user)->path = Copy(path);
                return static_cast<int>(TINYWEB_OK);
            }
        };
        Require(api_.handle(instance_, &request, &writer) == TINYWEB_OK, "business handle failed");
        return result;
    }

    Database database;

private:
    const TinywebPluginApi& api_;
    void* instance_ = nullptr;
};

void CheckFile(const Result& result, string_view path, uint32_t status = 200) {
    Require(result.path == path && result.status == status && result.body.empty(), "wrong file response");
}

constexpr string_view loginSql = "SELECT 1 FROM user WHERE username = ? AND "
                                 "CAST(password AS BINARY) = CAST(? AS BINARY) LIMIT 1";
constexpr string_view nameSql = "SELECT 1 FROM user WHERE username = ? LIMIT 1";
constexpr string_view insertSql = "INSERT INTO user(username,password) VALUES(?,?)";
constexpr string_view credentials = "username=alice&password=secret";
}

int main(int argc, char* argv[]) {
    if (argc != 2) {
        cerr << "Usage: businessTest BUSINESS_PLUGIN\n";
        return 1;
    }
    try {
        const auto closeLibrary = [](void* handle) { dlclose(handle); };
        const unique_ptr<void, decltype(closeLibrary)> library(dlopen(argv[1], RTLD_NOW | RTLD_LOCAL), closeLibrary);
        if (library == nullptr) {
            throw runtime_error(dlerror());
        }
        const auto getApi = reinterpret_cast<decltype(&tinyweb_plugin_get_api)>(
            dlsym(library.get(), "tinyweb_plugin_get_api"));
        Require(getApi != nullptr, "business entry point missing");
        const auto* api = getApi();
        Require(api != nullptr && api->abiVersion == TINYWEB_PLUGIN_ABI_VERSION &&
                api->structSize == sizeof(TinywebPluginApi), "unexpected ABI");

        Services services;
        const TinywebHostApi host{TINYWEB_HOST_API_VERSION, sizeof(TinywebHostApi), &services, GetService};
        Plugin plugin(*api, host);
        int passed = 0;
        int failed = 0;
        const auto run = [&](string_view name, auto test) {
            plugin.database = {};
            logMessages.clear();
            try {
                test();
                ++passed;
                cout << "PASS " << name << '\n';
            } catch (const exception& error) {
                ++failed;
                cerr << "FAIL " << name << ": " << error.what() << '\n';
            }
        };

        run("create requires both F02 host services", [&] {
            for (Services missing : {Services{nullptr, &logApi}, Services{&dbApi, nullptr}}) {
                auto unavailable = host;
                unavailable.user = &missing;
                void* instance = &missing;
                Require(api->create(&unavailable, &instance) == TINYWEB_ERROR && instance == nullptr,
                        "missing service was accepted");
            }
        });
        run("create rejects incompatible service tables", [&] {
            auto badDb = dbApi;
            ++badDb.apiVersion;
            Services incompatible{&badDb, &logApi};
            auto invalid = host;
            invalid.user = &incompatible;
            void* instance = &incompatible;
            Require(api->create(&invalid, &instance) == TINYWEB_ERROR && instance == nullptr,
                    "incompatible service version was accepted");
        });
        run("page aliases and logical resource paths resolve inside the plugin", [&] {
            CheckFile(plugin.Handle("GET", "/"), "/index.html");
            for (const string path : {"/index", "/register", "/login", "/welcome", "/video", "/picture"}) {
                CheckFile(plugin.Handle("GET", path), path + ".html");
            }
            CheckFile(plugin.Handle("GET", "/css/style.css"), "/css/style.css");
            CheckFile(plugin.Handle("HEAD", "/missing"), "/missing");
            CheckFile(plugin.Handle("GET", ""), "/400.html", 400);
            CheckFile(plugin.Handle("GET", "/" + string(TINYWEB_FILE_PATH_MAX, 'a')), "/404.html", 404);
            Require(plugin.database.calls.empty(), "file routes called the database");
        });
        run("version supports GET, HEAD and Allow on other methods", [&] {
            for (const string_view method : {"GET", "HEAD"}) {
                const auto result = plugin.Handle(method, "/api/version");
                Require(result.status == 200 && result.path.empty() && result.body == "TinyWebServer v-test\n" &&
                        result.contentType == "text/plain; charset=utf-8", "wrong version response");
            }
            const auto result = plugin.Handle("POST", "/api/version");
            Require(result.status == 405 && result.body == "Method Not Allowed\n" &&
                    result.headers == vector<pair<string, string>>{{"Allow", "GET, HEAD"}}, "wrong method response");
        });
        run("login decodes form fields into byte-exact SQL parameters", [&] {
            plugin.database.found = true;
            CheckFile(plugin.Handle("POST", "/login",
                "username=ignored&user%6Eame=a+b%26c%27%E4%BD%A0&password=%2B%3D%25%00&empty=&flag&&"),
                "/welcome.html");
            const auto& calls = plugin.database.calls;
            Require(calls.size() == 1 && !calls[0].update && calls[0].sql == loginSql &&
                    calls[0].params == vector<string>{"a b&c'\xe4\xbd\xa0", string("+=%\0", 4)},
                    "login SQL or the decoded parameters changed");
        });
        run("failed login accepts embedded equals and performs one lookup", [&] {
            CheckFile(plugin.Handle("POST", "/login.html", "username=alice&password=a=b"), "/error.html");
            const auto& calls = plugin.database.calls;
            Require(calls.size() == 1 && !calls[0].update && calls[0].params == vector<string>{"alice", "a=b"},
                    "login retried or split the value at a later equals sign");
        });
        run("registration first checks the name and then inserts one row", [&] {
            CheckFile(plugin.Handle("POST", "/register", credentials), "/welcome.html");
            const auto& calls = plugin.database.calls;
            Require(calls.size() == 2 && !calls[0].update && calls[0].sql == nameSql &&
                    calls[0].params == vector<string>{"alice"} && calls[1].update && calls[1].sql == insertSql &&
                    calls[1].params == vector<string>{"alice", "secret"}, "registration SQL or order changed");
        });
        run("an existing user is not inserted again", [&] {
            plugin.database.found = true;
            CheckFile(plugin.Handle("POST", "/register.html", credentials), "/error.html");
            Require(plugin.database.calls.size() == 1, "existing user attempted another insert");
        });
        run("duplicate key during insert does not retry the registration", [&] {
            plugin.database.updateResult = TINYWEB_DB_DUPLICATE_KEY;
            CheckFile(plugin.Handle("POST", "/register.html", credentials), "/error.html");
            Require(plugin.database.calls.size() == 2, "duplicate registration retried");
        });
        run("DB lookup failure logs a generic message and prevents writes", [&] {
            plugin.database.queryResult = TINYWEB_DB_UNAVAILABLE;
            CheckFile(plugin.Handle("POST", "/register", credentials), "/error.html");
            Require(plugin.database.calls.size() == 1 && logMessages == vector<pair<uint32_t, string>>{
                {TINYWEB_LOG_ERROR, "Cannot read user lookup result"}}, "lookup failure leaked data or attempted a write");
        });
        run("a successful statement must insert exactly one row", [&] {
            plugin.database.affectedRows = 0;
            CheckFile(plugin.Handle("POST", "/register", credentials), "/error.html");
            Require(plugin.database.calls.size() == 2 && logMessages == vector<pair<uint32_t, string>>{
                {TINYWEB_LOG_ERROR, "Cannot register user"}}, "zero-row insert was accepted");
        });
        run("malformed escapes and empty credentials are handled before DB use", [&] {
            for (const string_view body : {"password=%", "password=%2", "password=%GG"}) {
                CheckFile(plugin.Handle("POST", "/login", body), "/400.html", 400);
            }
            CheckFile(plugin.Handle("POST", "/picture", "password=%"), "/400.html", 400);
            CheckFile(plugin.Handle("POST", "/login", "username=alice&password="), "/error.html");
            CheckFile(plugin.Handle("POST", "/register", "username&password=secret"), "/error.html");
            Require(plugin.database.calls.empty(), "bad input called the database");
        });
        run("only form POSTs for login or registration access the database", [&] {
            const array headers = {formHeaders[0], TinywebHeaderView{Bytes("content-type"), Bytes("application/json")}};
            CheckFile(plugin.Handle("POST", "/login", "password=%", headers), "/login.html");
            CheckFile(plugin.Handle("POST", "/picture", credentials), "/picture.html");
            CheckFile(plugin.Handle("HEAD", "/login", credentials), "/login.html");
            Require(plugin.database.calls.empty(), "unrelated input triggered user lookup");
        });
        cout << passed << " passed, " << failed << " failed\n";
        return failed == 0 ? 0 : 1;
    } catch (const exception& error) {
        cerr << error.what() << '\n';
        return 1;
    }
}
