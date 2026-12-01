#include "versionhandler.h"

using namespace std;

Business::Response Business::HandleVersion(string_view method, string_view version) {
    if (method != "GET" && method != "HEAD") {
        auto response = Response::Text("Method Not Allowed\n", 405);
        response.headers.push_back({"Allow", "GET, HEAD"});
        return response;
    }
    string body = "TinyWebServer ";
    body.append(version);
    body += '\n';
    return Response::Text(move(body));
}
