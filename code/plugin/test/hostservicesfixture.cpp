#include "../hostservices_api.h"

#include <limits>
#include <new>
#include <string_view>

using namespace std;

namespace {

struct Services {
    const TinywebHostApi* host;
    const TinywebLogApi* log;
    const TinywebDbApi* db;
};

constexpr string_view label = "F02's sample";
constexpr char payload[] = {'A', '\0', 'B'};
constexpr string_view insertSql =
    "INSERT INTO hostservices_test(label,payload,null_value,empty_value,signed_value,unsigned_value,ratio) "
    "VALUES(?,?,?,?,?,?,?)";
constexpr string_view querySql =
    "SELECT payload,null_value,empty_value,REPEAT('x',260),signed_value,unsigned_value,ratio "
    "FROM hostservices_test WHERE label = ?";

TinywebBytesView Bytes(string_view text) noexcept {
    return {text.data(), text.size()};
}

string_view View(TinywebBytesView bytes) noexcept {
    if (bytes.size == 0) {
        return {};
    }
    return {bytes.data, bytes.size};
}

int Create(const TinywebHostApi* host, void** instance) noexcept {
    *instance = nullptr;
    const void* log = nullptr;
    const void* db = nullptr;
    if (host == nullptr || host->getService(host->user, Bytes(TINYWEB_LOG_SERVICE_NAME),
                                            TINYWEB_LOG_SERVICE_VERSION, &log) != TINYWEB_OK ||
        host->getService(host->user, Bytes(TINYWEB_DB_SERVICE_NAME), TINYWEB_DB_SERVICE_VERSION, &db) != TINYWEB_OK ||
        log == nullptr || db == nullptr) {
        return TINYWEB_ERROR;
    }
    const auto* logApi = static_cast<const TinywebLogApi*>(log);
    const auto* dbApi = static_cast<const TinywebDbApi*>(db);
    if (logApi->apiVersion != TINYWEB_LOG_SERVICE_VERSION || logApi->structSize != sizeof(TinywebLogApi) ||
        dbApi->apiVersion != TINYWEB_DB_SERVICE_VERSION || dbApi->structSize != sizeof(TinywebDbApi)) {
        return TINYWEB_ERROR;
    }
    *instance = new (nothrow) Services{host, logApi, dbApi};
    return *instance == nullptr ? TINYWEB_ERROR : TINYWEB_OK;
}

int CheckServices(const Services& services) noexcept {
    const auto* host = services.host;
    const void* missing = host;
    if (host->getService(host->user, Bytes(TINYWEB_DB_SERVICE_NAME), TINYWEB_DB_SERVICE_VERSION + 1, &missing) !=
            TINYWEB_UNSUPPORTED || missing != nullptr) {
        return TINYWEB_ERROR;
    }
    missing = host;
    if (host->getService(host->user, Bytes("fixture.unknown"), 1, &missing) != TINYWEB_UNSUPPORTED ||
        missing != nullptr) {
        return TINYWEB_ERROR;
    }
    constexpr char message[] = "F02 log 100% %s extra bytes";
    const auto* log = services.log;
    if (log->write(TINYWEB_LOG_DEBUG, Bytes("filtered debug message")) != TINYWEB_OK ||
        log->write(TINYWEB_LOG_WARN, {message, string_view("F02 log 100% %s").size()}) != TINYWEB_OK ||
        log->write(TINYWEB_LOG_ERROR + 1, Bytes("invalid level")) != TINYWEB_ERROR ||
        log->write(TINYWEB_LOG_WARN, {payload, sizeof(payload)}) != TINYWEB_ERROR) {
        return TINYWEB_ERROR;
    }
    return TINYWEB_OK;
}

int Insert(const TinywebDbApi& db, void* context) noexcept {
    const TinywebDbParam params[] = {
        {TINYWEB_DB_TEXT, {.bytes = Bytes(label)}},
        {TINYWEB_DB_BYTES, {.bytes = {payload, sizeof(payload)}}},
        {TINYWEB_DB_NULL, {}},
        {TINYWEB_DB_BYTES, {.bytes = {nullptr, 0}}},
        {TINYWEB_DB_INT64, {.integer = -42}},
        {TINYWEB_DB_UINT64, {.unsignedInteger = numeric_limits<uint64_t>::max()}},
        {TINYWEB_DB_DOUBLE, {.real = 1.25}},
    };
    TinywebDbUpdateResult result{999, 999};
    const int status = db.execute(context, Bytes(insertSql), params, 7, &result);
    if (status == TINYWEB_OK) {
        return result.affectedRows == 1 && result.insertId != 0 ? TINYWEB_OK : TINYWEB_ERROR;
    }
    return result.affectedRows == 0 && result.insertId == 0 ? status : TINYWEB_ERROR;
}

struct Rows {
    size_t count = 0;
    const TinywebDbApi* db = nullptr;
    void* context = nullptr;
    bool abort = false;
};

int ReadRow(void* user, const TinywebDbCell* cells, size_t count) noexcept {
    auto& rows = *static_cast<Rows*>(user);
    if (count != 7 || cells[0].isNull || View(cells[0].bytes) != string_view(payload, sizeof(payload)) ||
        !cells[1].isNull || cells[1].bytes.size != 0 || cells[2].isNull || cells[2].bytes.size != 0 ||
        cells[3].isNull || cells[3].bytes.size != 260 || View(cells[3].bytes).find_first_not_of('x') != string_view::npos ||
        View(cells[4].bytes) != "-42" || View(cells[5].bytes) != "18446744073709551615" ||
        View(cells[6].bytes) != "1.25") {
        return TINYWEB_ERROR;
    }
    ++rows.count;
    if (rows.abort) {
        if (rows.db->begin(rows.context) != TINYWEB_ERROR) {
            rows.count = 0;
        }
        return TINYWEB_ERROR;
    }
    return TINYWEB_OK;
}

int Select(const TinywebDbApi& db, void* context, Rows& rows) noexcept {
    const TinywebDbParam param{TINYWEB_DB_TEXT, {.bytes = Bytes(label)}};
    return db.query(context, Bytes(querySql), &param, 1, ReadRow, &rows);
}

int Run(const Services& services, const TinywebRequestView& request) noexcept {
    const auto scenario = View(request.query);
    if (scenario == "services") {
        return CheckServices(services);
    }
    const auto& db = *services.db;
    auto* context = request.hostContext;
    if (scenario == "unavailable") {
        return Insert(db, context) == TINYWEB_DB_UNAVAILABLE ? TINYWEB_OK : TINYWEB_ERROR;
    }
    if (scenario == "query") {
        Rows rows;
        return Select(db, context, rows) == TINYWEB_OK && rows.count == 1 ? TINYWEB_OK : TINYWEB_ERROR;
    }
    if (scenario == "no-rows") {
        Rows rows;
        return Select(db, context, rows) == TINYWEB_OK && rows.count == 0 ? TINYWEB_OK : TINYWEB_ERROR;
    }
    if (scenario == "query-error" || scenario == "row-limit") {
        Rows rows;
        const size_t delivered = scenario == "row-limit" ? 1024 : 0;
        return Select(db, context, rows) == TINYWEB_ERROR && rows.count == delivered
            ? TINYWEB_OK : TINYWEB_ERROR;
    }
    if (scenario == "abort-query") {
        Rows rows{0, &db, context, true};
        if (Select(db, context, rows) != TINYWEB_ERROR || rows.count != 1) {
            return TINYWEB_ERROR;
        }
        //回调中断后还可以在同一连接上执行下一条语句
        Rows retry;
        return Select(db, context, retry) == TINYWEB_OK && retry.count == 1
            ? TINYWEB_OK : TINYWEB_ERROR;
    }
    if (scenario == "invalid-arguments") {
        TinywebDbUpdateResult out{999, 999};
        if (db.execute(context, Bytes(insertSql), nullptr, 1, &out) != TINYWEB_ERROR ||
            out.affectedRows != 0 || out.insertId != 0 ||
            db.execute(nullptr, Bytes(insertSql), nullptr, 0, &out) != TINYWEB_ERROR ||
            db.query(context, Bytes(querySql), nullptr, 0, nullptr, nullptr) != TINYWEB_ERROR) {
            return TINYWEB_ERROR;
        }
        return TINYWEB_OK;
    }
    if (scenario == "wrong-statement-kind") {
        const TinywebDbParam param{TINYWEB_DB_TEXT, {.bytes = Bytes(label)}};
        TinywebDbUpdateResult out{};
        return db.execute(context, Bytes(querySql), &param, 1, &out) == TINYWEB_ERROR
            ? TINYWEB_OK : TINYWEB_ERROR;
    }
    if (scenario == "execute") {
        return Insert(db, context);
    }
    if (scenario == "roundtrip") {
        Rows rows;
        return Insert(db, context) == TINYWEB_OK && Select(db, context, rows) == TINYWEB_OK &&
               rows.count == 1 ? TINYWEB_OK : TINYWEB_ERROR;
    }
    if (db.begin(context) != TINYWEB_OK) {
        return TINYWEB_ERROR;
    }
    const auto result = Insert(db, context);
    if (scenario == "rollback-after-duplicate") {
        if (result != TINYWEB_DB_DUPLICATE_KEY || db.commit(context) != TINYWEB_ERROR) {
            return TINYWEB_ERROR;
        }
        return db.rollback(context);
    }
    if (result != TINYWEB_OK || scenario == "handle-error") {
        return TINYWEB_ERROR;
    }
    if (scenario == "commit") {
        return db.commit(context);
    }
    if (scenario == "rollback") {
        return db.rollback(context);
    }
    return scenario == "unclosed-transaction" ? TINYWEB_OK : TINYWEB_ERROR;
}

int Handle(void* instance, const TinywebRequestView* request, const TinywebResponseWriter* writer) noexcept {
    const int result = Run(*static_cast<const Services*>(instance), *request);
    if (result != TINYWEB_OK) {
        return result;
    }
    return writer->append(writer->user, "ok\n", 3);
}

void Destroy(void* instance) noexcept {
    delete static_cast<Services*>(instance);
}

} //namespace

extern "C" __attribute__((visibility("default")))
const TinywebPluginApi* tinyweb_plugin_get_api(void) {
    static const TinywebPluginApi api{
        TINYWEB_PLUGIN_ABI_VERSION, sizeof(TinywebPluginApi), Create, Handle, Destroy
    };
    return &api;
}
