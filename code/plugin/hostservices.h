#pragma once

#include "hostservices_api.h"

#include <optional>

#include "../pool/sqlconnRAII.h"

int GetHostService(void* user, TinywebBytesView name, uint32_t version, const void** service) noexcept;

class HostRequestContext {
public:
    HostRequestContext() = default;
    ~HostRequestContext();

    HostRequestContext(const HostRequestContext&) = delete;
    HostRequestContext& operator=(const HostRequestContext&) = delete;

    bool HasTransaction() const noexcept;

    static int Query(void* context, TinywebBytesView sql, const TinywebDbParam* params,
                     size_t count, TinywebDbRowSink sink, void* user) noexcept;
    static int Execute(void* context, TinywebBytesView sql, const TinywebDbParam* params,
                       size_t count, TinywebDbUpdateResult* out) noexcept;
    static int Begin(void* context) noexcept;
    static int Commit(void* context) noexcept;
    static int Rollback(void* context) noexcept;

private:
    enum class Transaction { None, Active, Failed };

    static int Run_(void* context, auto operation, bool allowFailed = false) noexcept;
    MYSQL* GetConnection_();

    std::optional<SqlConnRAII> lease_;
    MYSQL* connection_ = nullptr;
    Transaction transaction_ = Transaction::None;
    bool busy_ = false;
    bool unusable_ = false;
};
