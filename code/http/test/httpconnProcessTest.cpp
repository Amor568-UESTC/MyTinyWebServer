#include "../httpconn.h"
#include "../httpsconn.h"
#include "../../plugin/pluginmanager.h"

#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>

using namespace std;

namespace {
void Require(bool condition, const char* message) {
    if (!condition) {
        throw runtime_error(message);
    }
}

struct Site {
    filesystem::path root;
    string documentRoot;

    Site() {
        char pattern[] = "/tmp/tinyweb-process-test-XXXXXX";
        const char* directory = mkdtemp(pattern);
        Require(directory != nullptr, "mkdtemp failed");
        root = directory;
        filesystem::create_directory(root / "site");
        documentRoot = (root / "site").string();
        ofstream(root / "site/index.html") << "INDEX_PAGE";
        ofstream(root / "outside") << "PRIVATE_FILE";
        chmod((root / "site/index.html").c_str(), 0644);
        HttpConn::srcDir = documentRoot.c_str();
    }

    ~Site() {
        HttpConn::srcDir = nullptr;
        error_code ignored;
        filesystem::remove_all(root, ignored);
    }
};

class Connection : public HttpConn {
public:
    bool readClosed = false;
    bool IsReadClose() const override { return readClosed; }

    void Feed(const string& wire) { readBuff_.Append(wire); }

    string TakeResponse() {
        string wire(writeBuff_.Peek(), writeBuff_.ReadableBytes());
        if (iovCnt_ == 2) {
            wire.append(static_cast<const char*>(iov_[1].iov_base), iov_[1].iov_len);
        }
        //模拟完整发送后由连接管理者再次调用process
        writeBuff_.RetrieveAll();
        iov_[0] = {};
        iov_[1] = {};
        iovCnt_ = 0;
        return wire;
    }
};

class SecureConnection : public HttpsConn {
public:
    void Feed(const string& wire) { readBuff_.Append(wire); }
    string TakeResponse() {
        string wire(writeBuff_.Peek(), writeBuff_.ReadableBytes());
        writeBuff_.RetrieveAll();
        iov_[0] = {};
        iov_[1] = {};
        iovCnt_ = 0;
        return wire;
    }
};

shared_ptr<PluginManager> LoadManager(const string& path) {
    auto manager = make_shared<PluginManager>();
    manager->Reload(path);
    return manager;
}

void CheckResponse(const string& wire, int status, const string& body) {
    const auto end = wire.find("\r\n\r\n");
    const auto length = wire.find("Content-length: ");
    Require(wire.starts_with("HTTP/1.1 " + to_string(status) + " ") &&
            end != string::npos && length < end, "invalid response framing or status");
    Require(wire.substr(end + 4) == body && stoull(wire.substr(length + 16)) == body.size(),
            "wrong response body or length");
}

string Get(const string& path, bool keepAlive = false) {
    return "GET " + path + " HTTP/1.1\r\nConnection: " + (keepAlive ? "keep-alive" : "close") + "\r\n\r\n";
}
}

int main(int argc, char* argv[]) {
    if (argc != 4) {
        cerr << "Usage: httpconnProcessTest VERSION_PLUGIN FAILURE_PLUGIN BINARY_PLUGIN\n";
        return 1;
    }
    int passed = 0;
    int failed = 0;
    Site site;
    const auto run = [&](const char* name, const function<void()>& test) {
        try {
            test();
            ++passed;
            cout << "PASS " << name << '\n';
        } catch (const exception& error) {
            ++failed;
            cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    };
    run("root route still produces a mapped file response", [] {
        Connection connection;
        connection.Feed(Get("/"));
        Require(connection.process(), "complete request did not produce a response");
        CheckResponse(connection.TakeResponse(), 200, "INDEX_PAGE");
    });
    run("version endpoint copies text into the response buffer", [] {
        Connection connection;
        connection.Feed(Get("/api/version"));
        Require(connection.process(), "version request did not produce a response");
        const auto wire = connection.TakeResponse();
        CheckResponse(wire, 200, "TinyWebServer v1\n");
        Require(wire.find("Content-type: text/plain; charset=utf-8\r\n") != string::npos, "wrong version content type");
    });
    run("partial version request waits for remaining input", [] {
        Connection connection;
        connection.Feed("GET /api/ver");
        Require(!connection.process() && connection.ToWriteBytes() == 0, "partial request produced output");
        connection.Feed("sion HTTP/1.1\r\n\r\n");
        Require(connection.process(), "fragmented version request did not complete");
        CheckResponse(connection.TakeResponse(), 200, "TinyWebServer v1\n");
    });
    run("file then text pipeline resets mapping and keep-alive", [] {
        Connection connection;
        connection.Feed(Get("/", true) + Get("/api/version"));
        Require(connection.process() && connection.IsKeepAlive(), "first response did not keep the connection");
        CheckResponse(connection.TakeResponse(), 200, "INDEX_PAGE");
        Require(connection.process() && !connection.IsKeepAlive(), "second response ignored Connection close");
        CheckResponse(connection.TakeResponse(), 200, "TinyWebServer v1\n");
    });
    run("text then file pipeline uses the correct response kind", [] {
        Connection connection;
        connection.Feed(Get("/api/version", true) + Get("/"));
        Require(connection.process(), "first pipeline response missing");
        CheckResponse(connection.TakeResponse(), 200, "TinyWebServer v1\n");
        Require(connection.process(), "second pipeline response missing");
        CheckResponse(connection.TakeResponse(), 200, "INDEX_PAGE");
    });
    run("read-closed pipeline finishes its buffered requests", [] {
        Connection connection;
        connection.readClosed = true;
        connection.Feed(Get("/api/version", true) + Get("/api/version", true));
        Require(connection.process() && connection.IsKeepAlive(), "buffered next request was discarded");
        connection.TakeResponse();
        Require(connection.process() && !connection.IsKeepAlive(), "last response kept a read-closed connection");
        CheckResponse(connection.TakeResponse(), 200, "TinyWebServer v1\n");
    });
    run("invalid form returns 400 before reaching user verification", [] {
        Connection connection;
        connection.Feed("POST /login HTTP/1.1\r\nContent-Type: application/x-www-form-urlencoded\r\n"
                        "Content-Length: 3\r\nConnection: keep-alive\r\n\r\nx=%");
        Require(connection.process() && !connection.IsKeepAlive(), "invalid form did not close the response");
        Require(connection.TakeResponse().starts_with("HTTP/1.1 400 Bad Request\r\n"), "invalid form did not produce status 400");
    });
    run("business file result still respects the document root", [] {
        Connection connection;
        connection.Feed(Get("/../outside"));
        Require(connection.process(), "traversal response missing");
        const auto wire = connection.TakeResponse();
        Require(wire.starts_with("HTTP/1.1 403 Forbidden\r\n") && wire.find("PRIVATE_FILE") == string::npos,
                "handler bypassed the safe file opener");
    });
    run("connection retains its plugin and copies the response", [&] {
        string wire;
        weak_ptr<Module> observed;
        {
            auto manager = LoadManager(argv[1]);
            observed = manager->Snapshot();
            Connection connection;
            connection.SetPluginManager(manager);
            manager.reset();
            Require(!observed.expired(), "connection did not retain its module");
            connection.Feed(Get("/api/version"));
            Require(connection.process(), "plugin response missing");
            wire = connection.TakeResponse();
        }
        Require(observed.expired(), "connection retained its module after destruction");
        CheckResponse(wire, 200, "TinyWebServer v2\n");
    });
    run("file and plugin pipeline preserves response boundaries", [&] {
        Connection connection;
        connection.SetPluginManager(LoadManager(argv[1]));
        connection.Feed(Get("/", true) + Get("/api/version", true) + Get("/"));
        for (const string body : {"INDEX_PAGE", "TinyWebServer v2\n", "INDEX_PAGE"}) {
            Require(connection.process(), "pipeline response missing");
            CheckResponse(connection.TakeResponse(), 200, body);
        }
        Require(!connection.IsKeepAlive(), "pipeline ignored the final Connection close");
    });
    run("business plugin rejects malformed forms and closes the response", [&] {
        Connection connection;
        connection.SetPluginManager(LoadManager(argv[1]));
        connection.Feed("POST /login HTTP/1.1\r\nContent-Type: application/x-www-form-urlencoded\r\n"
                        "Content-Length: 3\r\nConnection: keep-alive\r\n\r\nx=%");
        Require(connection.process() && !connection.IsKeepAlive(), "invalid plugin form retained keep-alive");
        Require(connection.TakeResponse().starts_with("HTTP/1.1 400 Bad Request\r\n"), "plugin form did not produce 400");
    });
    run("unmatched business plugin paths use the host file lookup", [&] {
        Connection connection;
        connection.SetPluginManager(LoadManager(argv[1]));
        connection.Feed(Get("/missing"));
        Require(connection.process() && connection.TakeResponse().starts_with("HTTP/1.1 404 Not Found\r\n"),
                "missing business file did not produce 404");
    });
    run("plugin failure returns 500 and allows the next buffered request", [&] {
        const auto manager = LoadManager(argv[2]);
        Connection connection;
        connection.SetPluginManager(manager);
        connection.Feed(Get("/api/version", true) + Get("/"));
        Require(connection.process() && connection.IsKeepAlive(), "plugin failure broke valid framing");
        CheckResponse(connection.TakeResponse(), 500, "Internal Server Error\n");
        manager->Reload(argv[1]);
        Require(connection.process(), "request after plugin failure was lost");
        CheckResponse(connection.TakeResponse(), 200, "INDEX_PAGE");
    });
    run("HTTPS connection uses the same plugin dispatch", [&] {
        SecureConnection connection;
        connection.SetPluginManager(LoadManager(argv[1]));
        connection.Feed(Get("/api/version"));
        Require(connection.process(), "HTTPS inherited dispatch did not respond");
        CheckResponse(connection.TakeResponse(), 200, "TinyWebServer v2\n");
    });
    run("plugin binary body retains its exact HTTP length", [&] {
        Connection connection;
        connection.SetPluginManager(LoadManager(argv[3]));
        connection.Feed(Get("/api/version"));
        Require(connection.process(), "binary plugin response missing");
        CheckResponse(connection.TakeResponse(), 200, string("A\0B", 3));
    });
    const auto pluginDirectory = filesystem::path(argv[1]).parent_path();
    run("HEAD version retains the GET length and leaves the next response intact", [&] {
        Connection connection;
        connection.SetPluginManager(LoadManager(argv[1]));
        connection.Feed("HEAD /api/version?client=test HTTP/1.1\r\nConnection: keep-alive\r\n\r\n" +
                        Get("/api/version"));
        Require(connection.process() && connection.IsKeepAlive(), "HEAD did not keep the connection open");
        const auto wire = connection.TakeResponse();
        Require(wire.starts_with("HTTP/1.1 200 OK\r\n") &&
                wire.ends_with("Content-length: 17\r\n\r\n"), "HEAD sent a body or reported the wrong length");
        Require(connection.process(), "request after HEAD was lost");
        CheckResponse(connection.TakeResponse(), 200, "TinyWebServer v2\n");
    });
    run("version plugin returns method not allowed with Allow", [&] {
        Connection connection;
        connection.SetPluginManager(LoadManager(argv[1]));
        connection.Feed("POST /api/version HTTP/1.1\r\nContent-Length: 0\r\n\r\n");
        Require(connection.process(), "method response missing");
        const auto wire = connection.TakeResponse();
        CheckResponse(wire, 405, "Method Not Allowed\n");
        Require(wire.find("\r\nAllow: GET, HEAD\r\n") != string::npos, "405 response lost Allow");
    });
    run("HTTP plugin sees the complete request and publishes two cookie fields", [&] {
        Connection connection;
        connection.SetPluginManager(LoadManager((pluginDirectory / "httpExchange.so").string()));
        const string body("A\0B", 3);
        connection.Feed("POST /api/version?tag=a%20b?tail HTTP/1.1\r\n"
                        "Content-Type: application/octet-stream\r\n"
                        "X-Label: first\r\nx-label: second\r\nContent-Length: 3\r\n\r\n" + body);
        Require(connection.process(), "plugin exchange response missing");
        const auto wire = connection.TakeResponse();
        CheckResponse(wire, 201, body);
        Require(wire.find("\r\nContent-type: application/octet-stream\r\n") != string::npos &&
                wire.find("\r\nSet-Cookie: first=1; Path=/\r\nSet-Cookie: second=2; Path=/\r\n") != string::npos,
                "plugin content type or repeated headers were lost");
    });
    run("plugin file result uses its chosen file, status, and headers", [&] {
        Connection connection;
        connection.SetPluginManager(LoadManager((pluginDirectory / "fileResponse.so").string()));
        connection.Feed(Get("/api/version", true) + "HEAD /api/version HTTP/1.1\r\n\r\n");
        Require(connection.process(), "plugin file response missing");
        const auto wire = connection.TakeResponse();
        CheckResponse(wire, 404, "INDEX_PAGE");
        Require(wire.find("\r\nContent-type: application/octet-stream\r\n") != string::npos &&
                wire.find("\r\nX-File: plugin\r\n") != string::npos, "plugin file metadata was lost");
        Require(connection.process(), "HEAD file response missing");
        const auto head = connection.TakeResponse();
        Require(head.starts_with("HTTP/1.1 404 Not Found\r\n") &&
                head.ends_with("Content-length: 10\r\n\r\n"), "HEAD file has a body or incorrect length");
    });
    run("missing plugin file falls back to a complete host error response", [&] {
        Connection connection;
        connection.SetPluginManager(LoadManager((pluginDirectory / "fileResponse.so").string()));
        connection.Feed(Get("/api/version?missing"));
        Require(connection.process(), "missing file response absent");
        const auto wire = connection.TakeResponse();
        Require(wire.starts_with("HTTP/1.1 404 Not Found\r\n") &&
                wire.find("\r\nContent-type: text/html; charset=utf-8\r\n") != string::npos &&
                wire.find("\r\nX-File:") == string::npos && wire.find("File unavailable!") != string::npos,
                "file failure retained plugin file metadata or lost its error body");
    });
    run("bodyless plugin statuses delimit the next response correctly", [&] {
        const auto manager = LoadManager((pluginDirectory / "bodylessResponse.so").string());
        Connection connection;
        connection.SetPluginManager(manager);
        connection.Feed(Get("/api/version", true) + Get("/api/version?reset", true) +
                        Get("/api/version?unchanged", true) + Get("/"));
        for (const int status : {204, 205, 304}) {
            Require(connection.process() && connection.IsKeepAlive(), "bodyless response missing");
            const auto wire = connection.TakeResponse();
            Require(wire.starts_with("HTTP/1.1 " + to_string(status) + " ") &&
                    wire.find("\r\n\r\n") == wire.size() - 4, "bodyless response contains content");
            if (status == 205) {
                Require(wire.ends_with("Content-length: 0\r\n\r\n"), "205 lacks zero length");
            } else {
                Require(wire.find("Content-length:") == string::npos, "204 or 304 unexpectedly has a length");
            }
        }
        manager->Reload(argv[1]);
        Require(connection.process(), "request after bodyless responses was lost");
        CheckResponse(connection.TakeResponse(), 200, "INDEX_PAGE");
    });
    run("failed writer discards the plugin status and headers before serialization", [&] {
        const auto manager = LoadManager((pluginDirectory / "invalidResponse.so").string());
        Connection connection;
        connection.SetPluginManager(manager);
        connection.Feed(Get("/api/version?managed", true) + Get("/"));
        Require(connection.process(), "invalid plugin result produced no response");
        const auto wire = connection.TakeResponse();
        CheckResponse(wire, 500, "Internal Server Error\n");
        Require(wire.find("\r\nX-Partial:") == string::npos, "partial plugin response escaped");
        manager->Reload(argv[1]);
        Require(connection.process(), "failed writer corrupted the next response");
        CheckResponse(connection.TakeResponse(), 200, "INDEX_PAGE");
    });
    run("same connection uses the new plugin to resolve the next page", [&] {
        const auto manager = LoadManager((pluginDirectory / "fileResponse.so").string());
        Connection connection;
        connection.SetPluginManager(manager);
        connection.Feed(Get("/", true) + Get("/"));
        Require(connection.process() && connection.IsKeepAlive(), "old page response missing");
        CheckResponse(connection.TakeResponse(), 404, "INDEX_PAGE");
        manager->Reload(argv[1]);
        Require(connection.process(), "new page response missing");
        CheckResponse(connection.TakeResponse(), 200, "INDEX_PAGE");
    });
    run("same keep-alive connection selects a new version for its next request", [&] {
        const auto manager = LoadManager((pluginDirectory / "valid.so").string());
        weak_ptr<Module> old = manager->Snapshot();
        Connection connection;
        connection.SetPluginManager(manager);
        connection.Feed(Get("/api/version", true) + Get("/api/version"));
        Require(connection.process() && connection.IsKeepAlive(), "first response missing");
        const auto oldWire = connection.TakeResponse();
        manager->Reload(argv[1]);
        Require(old.expired(), "connection retained a stale module instead of the manager");
        CheckResponse(oldWire, 200, "TinyWebServer v1\n");
        Require(connection.process(), "second buffered request missing");
        CheckResponse(connection.TakeResponse(), 200, "TinyWebServer v2\n");
    });
    run("fragmented request takes its snapshot after parsing completes", [&] {
        const auto manager = LoadManager((pluginDirectory / "valid.so").string());
        Connection connection;
        connection.SetPluginManager(manager);
        connection.Feed("GET /api/ver");
        Require(!connection.process(), "partial request was dispatched");
        manager->Reload(argv[1]);
        connection.Feed("sion HTTP/1.1\r\n\r\n");
        Require(connection.process(), "completed request did not respond");
        CheckResponse(connection.TakeResponse(), 200, "TinyWebServer v2\n");
    });
    run("bad replacement preserves the version on an existing connection", [&] {
        const auto manager = LoadManager((pluginDirectory / "valid.so").string());
        Connection connection;
        connection.SetPluginManager(manager);
        bool rejected = false;
        try {
            manager->Reload((pluginDirectory / "badAbi.so").string());
        } catch (const exception&) {
            rejected = true;
        }
        Require(rejected, "invalid ABI was accepted");
        connection.Feed(Get("/api/version"));
        Require(connection.process(), "original plugin stopped responding");
        CheckResponse(connection.TakeResponse(), 200, "TinyWebServer v1\n");
    });
    run("HTTPS keep-alive dispatch also observes the replacement", [&] {
        const auto manager = LoadManager((pluginDirectory / "valid.so").string());
        SecureConnection connection;
        connection.SetPluginManager(manager);
        connection.Feed(Get("/api/version", true));
        Require(connection.process(), "first HTTPS dispatch missing");
        CheckResponse(connection.TakeResponse(), 200, "TinyWebServer v1\n");
        manager->Reload(argv[1]);
        connection.Feed(Get("/api/version"));
        Require(connection.process(), "second HTTPS dispatch missing");
        CheckResponse(connection.TakeResponse(), 200, "TinyWebServer v2\n");
    });
    cout << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
