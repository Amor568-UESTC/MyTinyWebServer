#pragma once

#include "common/businessresponse.h"
#include "user/userservice.h"

namespace Business {

class Application {
public:
    Application(const TinywebDbApi& db, const TinywebLogApi& log, std::string_view version)
        : users_(db, log), version_(version) {}

    Response Handle(const TinywebRequestView& request) const;

private:
    UserService users_;
    std::string version_;
};

} //namespace Business
