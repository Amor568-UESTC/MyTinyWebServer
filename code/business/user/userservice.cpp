#include "userservice.h"

#include "../common/bytesview.h"

using namespace std;

bool Business::UserService::Verify(void* context, string_view name, string_view password, bool isLogin) const {
    if (name.empty() || password.empty()) {
        return false;
    }

    const auto found = isLogin ? repository_.LoginMatches(context, name, password)
                               : repository_.NameExists(context, name);
    if (!found.has_value()) {
        log_.write(TINYWEB_LOG_ERROR, ToBytes("Cannot read user lookup result"));
        return false;
    }
    if (isLogin) {
        return *found;
    }
    if (*found) {
        return false;
    }

    const int result = repository_.Insert(context, name, password);
    if (result != TINYWEB_OK && result != TINYWEB_DB_DUPLICATE_KEY) {
        log_.write(TINYWEB_LOG_ERROR, ToBytes("Cannot register user"));
    }
    return result == TINYWEB_OK;
}
