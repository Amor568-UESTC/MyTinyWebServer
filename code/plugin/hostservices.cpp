#include "hostservices.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <string_view>
#include <type_traits>
#include <vector>

#include <mysql/mysqld_error.h>

#include "../log/log.h"

using namespace std;

namespace {

constexpr size_t maxLogBytes = 4 * 1024;
constexpr size_t maxSqlBytes = 64 * 1024;
constexpr size_t maxParameters = 256;
constexpr size_t maxParameterBytes = 4 * 1024 * 1024;
constexpr size_t maxColumns = 64;
constexpr size_t maxRows = 1024;
constexpr size_t maxResultBytes = 4 * 1024 * 1024;

int WriteLog(uint32_t level, TinywebBytesView message) noexcept {
    if (level > TINYWEB_LOG_ERROR || message.data == nullptr ||
        message.size == 0 || message.size > maxLogBytes) {
        return TINYWEB_ERROR;
    }
    const string_view text(message.data, message.size);
    if (ranges::any_of(text, [](unsigned char c) { return (c < 0x20 && c != '\t') || c == 0x7f; })) {
        return TINYWEB_ERROR;
    }
    try {
        LOG_BASE(static_cast<int>(level), "Plugin: %.*s", static_cast<int>(message.size), message.data);
        return TINYWEB_OK;
    } catch (...) {
        return TINYWEB_ERROR;
    }
}

int DatabaseError(const char* operation, unsigned int error) noexcept {
    try {
        //只记录操作和错误码,避免SQL或参数通过驱动错误文本泄露
        LOG_ERROR("Plugin database %s failed (%u)", operation, error);
    } catch (...) {
        //日志失败不能打断数据库清理
    }
    if (error == ER_DUP_ENTRY) {
        return TINYWEB_DB_DUPLICATE_KEY;
    }
    return TINYWEB_ERROR;
}

struct StatementDeleter {
    MYSQL* connection;
    bool& unusable;

    void operator()(MYSQL_STMT* statement) const noexcept {
        if (mysql_stmt_close(statement) != 0) {
            unusable = true;
            DatabaseError("close statement", mysql_errno(connection));
        }
    }
};
using Statement = unique_ptr<MYSQL_STMT, StatementDeleter>;

bool ValidStatement(TinywebBytesView sql, const TinywebDbParam* params, size_t count) {
    return sql.data != nullptr && sql.size != 0 && sql.size <= maxSqlBytes &&
           memchr(sql.data, '\0', sql.size) == nullptr &&
           count <= maxParameters && (params != nullptr || count == 0);
}

bool BindParameters(const TinywebDbParam* params, vector<MYSQL_BIND>& bindings,
                    vector<unsigned long>& lengths) {
    size_t totalBytes = 0;
    for (size_t i = 0; i < bindings.size(); ++i) {
        const auto& param = params[i];
        auto& bind = bindings[i];
        switch (param.type) {
            case TINYWEB_DB_NULL:
                bind.buffer_type = MYSQL_TYPE_NULL;
                break;
            case TINYWEB_DB_INT64:
                bind.buffer_type = MYSQL_TYPE_LONGLONG;
                bind.buffer = const_cast<int64_t*>(&param.value.integer);
                break;
            case TINYWEB_DB_UINT64:
                bind.buffer_type = MYSQL_TYPE_LONGLONG;
                bind.buffer = const_cast<uint64_t*>(&param.value.unsignedInteger);
                bind.is_unsigned = true;
                break;
            case TINYWEB_DB_DOUBLE:
                if (!isfinite(param.value.real)) {
                    return false;
                }
                bind.buffer_type = MYSQL_TYPE_DOUBLE;
                bind.buffer = const_cast<double*>(&param.value.real);
                break;
            case TINYWEB_DB_TEXT:
            case TINYWEB_DB_BYTES: {
                const auto bytes = param.value.bytes;
                if ((bytes.data == nullptr && bytes.size != 0) || bytes.size > maxParameterBytes - totalBytes) {
                    return false;
                }
                totalBytes += bytes.size;
                lengths[i] = static_cast<unsigned long>(bytes.size);
                bind.buffer_type = param.type == TINYWEB_DB_TEXT ? MYSQL_TYPE_STRING : MYSQL_TYPE_BLOB;
                bind.buffer = const_cast<char*>(bytes.size == 0 ? "" : bytes.data);
                bind.buffer_length = lengths[i];
                bind.length = &lengths[i];
                break;
            }
            default:
                return false;
        }
    }
    return true;
}

int RunStatement(MYSQL* connection, bool& unusable, TinywebBytesView sql,
                 const TinywebDbParam* params, size_t count, bool expectsRows, auto consume) {
    vector<MYSQL_BIND> bindings(count);
    vector<unsigned long> lengths(count);
    if (!BindParameters(params, bindings, lengths)) {
        return TINYWEB_ERROR;
    }
    Statement statement(mysql_stmt_init(connection), {connection, unusable});
    if (!statement) {
        return DatabaseError("create statement", mysql_errno(connection));
    }
    auto* stmt = statement.get();
    if (mysql_stmt_prepare(stmt, sql.data, static_cast<unsigned long>(sql.size)) != 0) {
        return DatabaseError("prepare statement", mysql_stmt_errno(stmt));
    }
    if (mysql_stmt_param_count(stmt) != count || (mysql_stmt_field_count(stmt) != 0) != expectsRows) {
        return TINYWEB_ERROR;
    }
    if (count != 0 && mysql_stmt_bind_param(stmt, bindings.data()) != 0) {
        return DatabaseError("bind parameters", mysql_stmt_errno(stmt));
    }
    if (mysql_stmt_execute(stmt) != 0) {
        return DatabaseError("execute statement", mysql_stmt_errno(stmt));
    }
    if ((mysql_stmt_field_count(stmt) != 0) != expectsRows) {
        return TINYWEB_ERROR;
    }
    const int result = consume(stmt);
    if (result == TINYWEB_OK && mysql_more_results(connection)) {
        //当前契约只返回一个结果集,语句析构负责清理未读取的结果
        return TINYWEB_ERROR;
    }
    return result;
}

using BindFlag = remove_pointer_t<decltype(MYSQL_BIND{}.is_null)>;

struct ColumnBuffer {
    array<char, 128> data{};
    string overflow;
    unsigned long length = 0;
    BindFlag isNull = false;
    BindFlag truncated = false;
};

int ReadRows(MYSQL_STMT* stmt, TinywebDbRowSink sink, void* user) {
    const unsigned int count = mysql_stmt_field_count(stmt);
    if (count == 0 || count > maxColumns) {
        return TINYWEB_ERROR;
    }
    vector<ColumnBuffer> columns(count);
    vector<MYSQL_BIND> bindings(count);
    vector<TinywebDbCell> cells(count);
    for (unsigned int i = 0; i < count; ++i) {
        auto& column = columns[i];
        auto& bind = bindings[i];
        bind.buffer_type = MYSQL_TYPE_STRING;
        bind.buffer = column.data.data();
        bind.buffer_length = column.data.size();
        bind.length = &column.length;
        bind.is_null = &column.isNull;
        bind.error = &column.truncated;
    }
    if (mysql_stmt_bind_result(stmt, bindings.data()) != 0) {
        return DatabaseError("bind result", mysql_stmt_errno(stmt));
    }
    size_t rows = 0;
    size_t totalBytes = 0;
    for (;;) {
        const int fetched = mysql_stmt_fetch(stmt);
        if (fetched == MYSQL_NO_DATA) {
            return TINYWEB_OK;
        }
        if (fetched != 0 && fetched != MYSQL_DATA_TRUNCATED) {
            return DatabaseError("fetch row", mysql_stmt_errno(stmt));
        }
        if (rows == maxRows) {
            return TINYWEB_ERROR;
        }
        ++rows;
        for (unsigned int i = 0; i < count; ++i) {
            auto& column = columns[i];
            if (column.isNull) {
                cells[i] = {{nullptr, 0}, 1};
                continue;
            }
            if (column.length > maxResultBytes - totalBytes) {
                return TINYWEB_ERROR;
            }
            totalBytes += column.length;
            const char* data = column.data.data();
            if (column.truncated || column.length > column.data.size()) {
                //按实际长度重读当前列,保留二进制中的NUL
                column.overflow.resize(column.length);
                unsigned long length = 0;
                BindFlag truncated = false;
                MYSQL_BIND full{};
                full.buffer_type = MYSQL_TYPE_STRING;
                full.buffer = column.overflow.data();
                full.buffer_length = column.length;
                full.length = &length;
                full.error = &truncated;
                if (mysql_stmt_fetch_column(stmt, &full, i, 0) != 0) {
                    return DatabaseError("fetch column", mysql_stmt_errno(stmt));
                }
                if (truncated || length != column.length) {
                    return TINYWEB_ERROR;
                }
                data = column.overflow.data();
            }
            cells[i] = {{data, column.length}, 0};
        }
        if (sink(user, cells.data(), cells.size()) != TINYWEB_OK) {
            return TINYWEB_ERROR;
        }
    }
}

constexpr TinywebLogApi logService{TINYWEB_LOG_SERVICE_VERSION, sizeof(TinywebLogApi), WriteLog};
constexpr TinywebDbApi databaseService{
    TINYWEB_DB_SERVICE_VERSION, sizeof(TinywebDbApi),
    HostRequestContext::Query, HostRequestContext::Execute,
    HostRequestContext::Begin, HostRequestContext::Commit, HostRequestContext::Rollback
};

} //namespace

int GetHostService(void*, TinywebBytesView name, uint32_t version, const void** service) noexcept {
    if (service == nullptr) {
        return TINYWEB_ERROR;
    }
    *service = nullptr;
    if (name.data == nullptr && name.size != 0) {
        return TINYWEB_ERROR;
    }
    const string_view key = name.size == 0 ? string_view{} : string_view(name.data, name.size);
    if (key == TINYWEB_LOG_SERVICE_NAME && version == TINYWEB_LOG_SERVICE_VERSION) {
        *service = &logService;
    } else if (key == TINYWEB_DB_SERVICE_NAME && version == TINYWEB_DB_SERVICE_VERSION) {
        *service = &databaseService;
    } else {
        return TINYWEB_UNSUPPORTED;
    }
    return TINYWEB_OK;
}

HostRequestContext::~HostRequestContext() {
    if (connection_ == nullptr) {
        return;
    }
    if (HasTransaction() && !unusable_ && mysql_rollback(connection_) != 0) {
        unusable_ = true;
        DatabaseError("rollback", mysql_errno(connection_));
    }
    if (!unusable_ && !lease_->ResetSession()) {
        unusable_ = true;
        DatabaseError("reset connection", mysql_errno(connection_));
    }
    if (unusable_) {
        lease_->Discard();
    }
}

bool HostRequestContext::HasTransaction() const noexcept {
    return transaction_ != Transaction::None;
}

MYSQL* HostRequestContext::GetConnection_() {
    if (!lease_) {
        lease_.emplace(&connection_, SqlConnPool::Instance());
    }
    return connection_;
}

int HostRequestContext::Run_(void* context, auto operation, bool allowFailed) noexcept {
    if (context == nullptr) {
        return TINYWEB_ERROR;
    }
    auto& request = *static_cast<HostRequestContext*>(context);
    if (request.busy_ || request.unusable_ ||
        (!allowFailed && request.transaction_ == Transaction::Failed)) {
        return TINYWEB_ERROR;
    }
    request.busy_ = true;
    int result = TINYWEB_ERROR;
    try {
        result = operation(request);
    } catch (...) {
        //C ABI回调不能向外抛异常,语句由RAII回收
    }
    request.busy_ = false;
    if (request.unusable_) {
        result = TINYWEB_ERROR;
    }
    if (result != TINYWEB_OK && request.transaction_ == Transaction::Active) {
        request.transaction_ = Transaction::Failed;
    }
    return result;
}

int HostRequestContext::Query(void* context, TinywebBytesView sql, const TinywebDbParam* params,
                              size_t count, TinywebDbRowSink sink, void* user) noexcept {
    return Run_(context, [&](HostRequestContext& request) -> int {
        if (sink == nullptr || !ValidStatement(sql, params, count)) {
            return TINYWEB_ERROR;
        }
        auto* connection = request.GetConnection_();
        if (connection == nullptr) {
            return TINYWEB_DB_UNAVAILABLE;
        }
        return RunStatement(connection, request.unusable_, sql, params, count, true,
                            [&](MYSQL_STMT* statement) { return ReadRows(statement, sink, user); });
    });
}

int HostRequestContext::Execute(void* context, TinywebBytesView sql, const TinywebDbParam* params,
                                size_t count, TinywebDbUpdateResult* out) noexcept {
    if (out != nullptr) {
        *out = {};
    }
    TinywebDbUpdateResult update{};
    const int result = Run_(context, [&](HostRequestContext& request) -> int {
        if (out == nullptr || !ValidStatement(sql, params, count)) {
            return TINYWEB_ERROR;
        }
        auto* connection = request.GetConnection_();
        if (connection == nullptr) {
            return TINYWEB_DB_UNAVAILABLE;
        }
        return RunStatement(connection, request.unusable_, sql, params, count, false, [&](MYSQL_STMT* statement) -> int {
            const auto affectedRows = mysql_stmt_affected_rows(statement);
            if (affectedRows == numeric_limits<my_ulonglong>::max()) {
                return DatabaseError("read affected rows", mysql_stmt_errno(statement));
            }
            update = {affectedRows, mysql_stmt_insert_id(statement)};
            return TINYWEB_OK;
        });
    });
    if (result == TINYWEB_OK) {
        *out = update;
    }
    return result;
}

int HostRequestContext::Begin(void* context) noexcept {
    return Run_(context, [](HostRequestContext& request) -> int {
        if (request.HasTransaction()) {
            return TINYWEB_ERROR;
        }
        auto* connection = request.GetConnection_();
        if (connection == nullptr) {
            return TINYWEB_DB_UNAVAILABLE;
        }
        if (mysql_query(connection, "START TRANSACTION") != 0) {
            return DatabaseError("begin", mysql_errno(connection));
        }
        request.transaction_ = Transaction::Active;
        return TINYWEB_OK;
    });
}

int HostRequestContext::Commit(void* context) noexcept {
    return Run_(context, [](HostRequestContext& request) -> int {
        if (!request.HasTransaction()) {
            return TINYWEB_ERROR;
        }
        if (mysql_commit(request.connection_) != 0) {
            return DatabaseError("commit", mysql_errno(request.connection_));
        }
        request.transaction_ = Transaction::None;
        return TINYWEB_OK;
    });
}

int HostRequestContext::Rollback(void* context) noexcept {
    return Run_(context, [](HostRequestContext& request) -> int {
        if (!request.HasTransaction()) {
            return TINYWEB_ERROR;
        }
        if (mysql_rollback(request.connection_) != 0) {
            request.unusable_ = true;
            return DatabaseError("rollback", mysql_errno(request.connection_));
        }
        request.transaction_ = Transaction::None;
        return TINYWEB_OK;
    }, true);
}
