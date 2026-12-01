#include "pagehandler.h"

#include "../../plugin/plugin_api.h"

#include <algorithm>

using namespace std;

Business::Response Business::HandlePage(string_view path) {
    if (path.empty() || path.front() != '/' || ranges::any_of(path, [](unsigned char c) {
            return c < 0x20 || c == 0x7f;
        })) {
        return Response::File("/400.html", 400);
    }
    if (path.size() > TINYWEB_FILE_PATH_MAX) {
        return Response::File("/404.html", 404);
    }
    if (path == "/") {
        return Response::File("/index.html");
    }
    constexpr string_view aliases[] = {"/index", "/register", "/login", "/welcome", "/video", "/picture"};
    if (ranges::find(aliases, path) != ranges::end(aliases)) {
        return Response::File(string(path) + ".html");
    }
    return Response::File(path);
}
