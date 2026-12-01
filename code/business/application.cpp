#include "application.h"

#include "common/bytesview.h"
#include "page/pagehandler.h"
#include "system/versionhandler.h"
#include "user/userhandler.h"

using namespace std;

namespace Business {
namespace {
bool HasFormContentType(const TinywebRequestView& request) {
    for (size_t i = request.headerCount; i > 0; --i) {
        const auto& header = request.headers[i - 1];
        if (ToStringView(header.name) == "content-type") {
            return FormUrlencoded::IsContentType(ToStringView(header.value));
        }
    }
    return false;
}
} //namespace

Response Application::Handle(const TinywebRequestView& request) const {
    const auto method = ToStringView(request.method);
    const auto path = ToStringView(request.path);
    const bool isForm = method == "POST" && HasFormContentType(request);

    FormUrlencoded::Fields fields;
    if (isForm && !FormUrlencoded::Parse(ToStringView(request.body), fields)) {
        return Response::File("/400.html", 400);
    }

    if (path == "/api/version") {
        return HandleVersion(method, version_);
    }

    auto response = HandlePage(path);
    if (isForm && (response.content == "/login.html" || response.content == "/register.html")) {
        return HandleUser(users_, request.hostContext, response.content == "/login.html", fields);
    }
    return response;
}

} //namespace Business
