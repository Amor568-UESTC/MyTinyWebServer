#pragma once

#include <stdexcept>
#include <string_view>

#include "../../http/httprequest.h"

inline HttpRequest ParsePluginRequest(
    std::string_view wire = "GET /api/version HTTP/1.1\r\n\r\n") {
    HttpRequest request;
    Buffer buffer;
    buffer.Append(wire.data(), wire.size());
    if (request.parse(buffer) != HttpRequest::ParseRes::Complete || buffer.ReadableBytes() != 0) {
        throw std::runtime_error("Cannot parse the plugin test request");
    }
    return request;
}
