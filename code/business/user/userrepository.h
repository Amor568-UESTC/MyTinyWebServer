#pragma once

#include "../../plugin/hostservices_api.h"

#include <optional>
#include <span>
#include <string_view>

namespace Business {

class UserRepository {
public:
    explicit UserRepository(const TinywebDbApi& db) : db_(db) {}

    std::optional<bool> LoginMatches(void* context, std::string_view name, std::string_view password) const;
    std::optional<bool> NameExists(void* context, std::string_view name) const;
    int Insert(void* context, std::string_view name, std::string_view password) const;

private:
    std::optional<bool> QueryExists_(void* context, std::string_view sql,
                                    std::span<const TinywebDbParam> params) const;

    const TinywebDbApi& db_;
};

} //namespace Business
