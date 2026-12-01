#include "userrepository.h"

#include "../common/bytesview.h"

#include <iterator>

using namespace std;

namespace Business {
namespace {
TinywebDbParam TextParam(string_view value) {
    return {TINYWEB_DB_TEXT, {.bytes = ToBytes(value)}};
}

int MarkFound(void* user, const TinywebDbCell*, size_t) noexcept {
    *static_cast<bool*>(user) = true;
    return TINYWEB_OK;
}
} //namespace

optional<bool> UserRepository::QueryExists_(void* context, string_view sql,
                                            span<const TinywebDbParam> params) const {
    bool found = false;
    if (db_.query(context, ToBytes(sql), params.data(), params.size(), MarkFound, &found) != TINYWEB_OK) {
        return nullopt;
    }
    return found;
}

optional<bool> UserRepository::LoginMatches(void* context, string_view name, string_view password) const {
    const TinywebDbParam params[] = {TextParam(name), TextParam(password)};
    return QueryExists_(context, "SELECT 1 FROM user WHERE username = ? AND "
                        "CAST(password AS BINARY) = CAST(? AS BINARY) LIMIT 1", params);
}

optional<bool> UserRepository::NameExists(void* context, string_view name) const {
    const TinywebDbParam params[] = {TextParam(name)};
    return QueryExists_(context, "SELECT 1 FROM user WHERE username = ? LIMIT 1", params);
}

int UserRepository::Insert(void* context, string_view name, string_view password) const {
    const TinywebDbParam params[] = {TextParam(name), TextParam(password)};
    TinywebDbUpdateResult update{};
    const int result = db_.execute(context, ToBytes("INSERT INTO user(username,password) VALUES(?,?)"),
                                   params, size(params), &update);
    if (result == TINYWEB_OK && update.affectedRows != 1) {
        return TINYWEB_ERROR;
    }
    return result;
}

} //namespace Business
