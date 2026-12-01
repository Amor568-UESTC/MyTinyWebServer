#pragma once

#include "handlerresult.h"
#include "userservice.h"
#include "../http/httprequest.h"

#include <memory>

class Module;

class RequestHandler {
public:
    using UserVerifier = bool (*)(const std::string&, const std::string&, bool);

    explicit RequestHandler(std::shared_ptr<Module> module = nullptr,
                            UserVerifier verifier = UserService::Verify);
    HandlerResult Handle(const HttpRequest& request) const;

private:
    HandlerResult HandleWithoutPlugin_(const HttpRequest& request) const;

    UserVerifier verifier_;
    std::shared_ptr<Module> module_;
};
