#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../http/httpmessage.h"

namespace Business {

struct Response {
    enum class Kind { File, Text };

    Kind kind;
    std::uint32_t status;
    std::string content;
    std::vector<HttpHeader> headers;

    static Response File(std::string_view path, std::uint32_t status = 200) {
        return {Kind::File, status, std::string(path), {}};
    }

    static Response Text(std::string body, std::uint32_t status = 200) {
        return {Kind::Text, status, std::move(body), {}};
    }
};

} //namespace Business
