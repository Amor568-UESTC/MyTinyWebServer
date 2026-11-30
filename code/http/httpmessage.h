#pragma once

#include <string>

struct HttpHeader {
    std::string name;
    std::string value;
};

inline constexpr bool IsBodylessStatus(int status) noexcept {
    return status == 204 || status == 205 || status == 304;
}
