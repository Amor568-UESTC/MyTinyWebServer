#pragma once

#include "userrepository.h"

namespace Business {

class UserService {
public:
    UserService(const TinywebDbApi& db, const TinywebLogApi& log) : repository_(db), log_(log) {}

    bool Verify(void* context, std::string_view name, std::string_view password, bool isLogin) const;

private:
    UserRepository repository_;
    const TinywebLogApi& log_;
};

} //namespace Business
