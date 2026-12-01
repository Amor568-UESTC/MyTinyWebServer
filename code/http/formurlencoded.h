#pragma once

#include <string>
#include <string_view>
#include <unordered_map>

namespace FormUrlencoded {

using Fields = std::unordered_map<std::string, std::string>;

bool IsContentType(std::string_view value);
bool Parse(std::string_view body, Fields& fields);
const std::string& Get(const Fields& fields, const std::string& name);

} //namespace FormUrlencoded
