#pragma once

#include <string_view>

#include "../../plugin/plugin_api.h"

namespace Business {

inline TinywebBytesView ToBytes(std::string_view value) noexcept {
    return {value.data(), value.size()};
}

inline std::string_view ToStringView(TinywebBytesView value) noexcept {
    return value.size == 0 ? std::string_view{} : std::string_view(value.data, value.size);
}

} //namespace Business
