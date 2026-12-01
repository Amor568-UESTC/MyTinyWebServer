#include "../module.h"
#include "../hostservices_api.h"
#include "requestfixture.h"

#include "../../log/log.h"
#include "../../pool/sqlconnpool.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <mysql/mysqld_error.h>

using namespace std;

namespace {

constexpr char payload[] = {'A', '\0', 'B'};
constexpr unsigned int columnCount = 7;
string_view scenario;
string events;
int statementCount = 0;
int connectionCount = 0;

struct Connection {
    bool transaction = false;
    bool statementOpen = false;
};

struct Statement {
    Connection* connection;
    string sql;
    vector<MYSQL_BIND> params;
    vector<MYSQL_BIND> results;
    unsigned int error = 0;
    size_t nextRow = 0;
};

struct Case {
    string_view name;
    string_view query;
    string_view expectedEvents;
    bool fails = false;
    bool closesConnection = false;
};

constexpr Case cases[] = {
    {"services", "services", ""},
    {"unavailable", "unavailable", ""},
    {"roundtrip", "roundtrip", "ececsd"},
    {"no-rows", "no-rows", "ecsd"},
    {"abort-query", "abort-query", "ececsd"},
    {"invalid-arguments", "invalid-arguments", ""},
    {"wrong-statement-kind", "wrong-statement-kind", "csd"},
    {"prepare-failure", "execute", "csd", true},
    {"bind-failure", "execute", "csd", true},
    {"fetch-failure", "query-error", "ecsd"},
    {"too-many-rows", "row-limit", "ecsd"},
    {"multiple-results", "execute", "ecsd", true},
    {"commit", "commit", "becksd"},
    {"rollback", "rollback", "becrsd"},
    {"unclosed-transaction", "unclosed-transaction", "becrsd", true},
    {"handle-error", "handle-error", "becrsd", true},
    {"rollback-after-duplicate", "rollback-after-duplicate", "becrsd"},
    {"commit-failure", "commit", "beckrsd", true},
    {"rollback-failure", "rollback", "becrx", true, true},
    {"statement-close-failure", "execute", "ecx", true, true},
    {"reset-failure", "execute", "ecsx", false, true},
    {"schema-reset-failure", "execute", "ecsdx", false, true},
};

void Require(bool ok, const string& message) {
    if (!ok) {
        throw runtime_error(message);
    }
}

Connection& AsConnection(MYSQL* value) {
    return *reinterpret_cast<Connection*>(value);
}

Statement& AsStatement(MYSQL_STMT* value) {
    return *reinterpret_cast<Statement*>(value);
}

bool IsQuery(const Statement& statement) {
    return statement.sql.starts_with("SELECT ");
}

bool IsBoundBytes(const MYSQL_BIND& param, enum_field_types type, string_view value) {
    return param.buffer_type == type && param.buffer != nullptr && param.length != nullptr &&
           *param.length == value.size() && param.buffer_length == value.size() &&
           string_view(static_cast<const char*>(param.buffer), value.size()) == value;
}

void CheckParameters(const Statement& statement) {
    const auto& params = statement.params;
    const bool query = IsQuery(statement);
    Require(params.size() == (query ? 1 : 7), "Unexpected number of parameters");
    Require(IsBoundBytes(params[0], MYSQL_TYPE_STRING, "F02's sample"), "Text input was mangled");
    if (query) {
        return;
    }
    Require(IsBoundBytes(params[1], MYSQL_TYPE_BLOB, string_view(payload, sizeof(payload))) &&
            params[2].buffer_type == MYSQL_TYPE_NULL &&
            IsBoundBytes(params[3], MYSQL_TYPE_BLOB, ""), "NULL or binary input was mangled");
    Require(params[4].buffer_type == MYSQL_TYPE_LONGLONG && !params[4].is_unsigned &&
            *static_cast<const int64_t*>(params[4].buffer) == -42 &&
            params[5].buffer_type == MYSQL_TYPE_LONGLONG && params[5].is_unsigned &&
            *static_cast<const uint64_t*>(params[5].buffer) == numeric_limits<uint64_t>::max() &&
            params[6].buffer_type == MYSQL_TYPE_DOUBLE &&
            *static_cast<const double*>(params[6].buffer) == 1.25, "Numeric input was mangled");
}

bool FillColumn(MYSQL_BIND& bind, unsigned int index) {
    static const string longValue(260, 'x');
    const array<string_view, columnCount> values{
        string_view(payload, sizeof(payload)), "", "", longValue, "-42", "18446744073709551615", "1.25"
    };
    Require(bind.buffer_type == MYSQL_TYPE_STRING && bind.length != nullptr && bind.error != nullptr,
            "Unexpected result binding");
    if (bind.is_null != nullptr) {
        *bind.is_null = index == 1;
    }
    const auto value = values.at(index);
    *bind.length = value.size();
    const size_t copied = min<size_t>(bind.buffer_length, value.size());
    if (copied != 0) {
        char_traits<char>::copy(static_cast<char*>(bind.buffer), value.data(), copied);
    }
    const bool truncated = copied < value.size();
    *bind.error = truncated;
    return truncated;
}

struct LogDirectory {
    filesystem::path path;

    explicit LogDirectory(bool enabled) {
        if (enabled) {
            char pattern[] = "/tmp/tinyweb-hostservices-log-XXXXXX";
            const char* directory = mkdtemp(pattern);
            Require(directory != nullptr, "Cannot create test log directory");
            path = directory;
            Log::Instance()->init(TINYWEB_LOG_WARN, path.c_str(), ".log", 0);
        }
    }

    ~LogDirectory() {
        if (!path.empty()) {
            error_code ignored;
            filesystem::remove_all(path, ignored);
        }
    }

    string Read() const {
        string text;
        for (const auto& entry : filesystem::directory_iterator(path)) {
            ifstream file(entry.path());
            text.append(istreambuf_iterator<char>(file), {});
        }
        return text;
    }
};

} //namespace

extern "C" int __wrap_mysql_server_init(int, char**, char**) { return 0; }

extern "C" MYSQL* __wrap_mysql_init(MYSQL*) {
    ++connectionCount;
    return reinterpret_cast<MYSQL*>(new Connection);
}

extern "C" MYSQL* __wrap_mysql_real_connect(MYSQL* conn, const char*, const char*, const char*, const char*,
                                            unsigned int, const char*, unsigned long) {
    return conn;
}

extern "C" unsigned int __wrap_mysql_errno(MYSQL*) { return 2013; }

extern "C" void __wrap_mysql_close(MYSQL* conn) {
    assert(!AsConnection(conn).statementOpen);
    events += 'x';
    --connectionCount;
    delete &AsConnection(conn);
}

extern "C" auto __wrap_mysql_thread_init() -> decltype(mysql_thread_init()) { return 0; }
extern "C" void __wrap_mysql_thread_end() {}

extern "C" int __wrap_mysql_query(MYSQL* conn, const char* sql) {
    auto& connection = AsConnection(conn);
    Require(string_view(sql) == "START TRANSACTION" && !connection.transaction && !connection.statementOpen,
            "Unexpected transaction start");
    events += 'b';
    connection.transaction = true;
    return 0;
}

extern "C" auto __wrap_mysql_commit(MYSQL* conn) -> decltype(mysql_commit(conn)) {
    auto& connection = AsConnection(conn);
    Require(connection.transaction && !connection.statementOpen, "Commit used a different or busy connection");
    events += 'k';
    if (scenario == "commit-failure") {
        return true;
    }
    connection.transaction = false;
    return false;
}

extern "C" auto __wrap_mysql_rollback(MYSQL* conn) -> decltype(mysql_rollback(conn)) {
    auto& connection = AsConnection(conn);
    assert(connection.transaction && !connection.statementOpen);
    events += 'r';
    if (scenario == "rollback-failure") {
        return true;
    }
    connection.transaction = false;
    return false;
}

extern "C" int __wrap_mysql_reset_connection(MYSQL* conn) {
    assert(!AsConnection(conn).transaction && !AsConnection(conn).statementOpen);
    events += 's';
    return scenario == "reset-failure" ? 1 : 0;
}

extern "C" int __wrap_mysql_select_db(MYSQL*, const char* db) {
    assert(string_view(db) == "tinyweb_test");
    events += 'd';
    return scenario == "schema-reset-failure" ? 1 : 0;
}

extern "C" auto __wrap_mysql_more_results(MYSQL* conn) -> decltype(mysql_more_results(conn)) {
    return scenario == "multiple-results";
}

extern "C" MYSQL_STMT* __wrap_mysql_stmt_init(MYSQL* conn) {
    auto& connection = AsConnection(conn);
    Require(!connection.statementOpen, "Previous statement still occupies the connection");
    auto statement = make_unique<Statement>();
    statement->connection = &connection;
    connection.statementOpen = true;
    ++statementCount;
    return reinterpret_cast<MYSQL_STMT*>(statement.release());
}

extern "C" int __wrap_mysql_stmt_prepare(MYSQL_STMT* stmt, const char* text, unsigned long size) {
    auto& statement = AsStatement(stmt);
    statement.sql.assign(text, size);
    Require(statement.sql.find("F02's sample") == string::npos, "Input was inserted into SQL text");
    statement.error = 1064;
    return scenario == "prepare-failure" ? 1 : 0;
}

extern "C" unsigned long __wrap_mysql_stmt_param_count(MYSQL_STMT* stmt) {
    return static_cast<unsigned long>(ranges::count(AsStatement(stmt).sql, '?'));
}

extern "C" unsigned int __wrap_mysql_stmt_field_count(MYSQL_STMT* stmt) {
    return IsQuery(AsStatement(stmt)) ? columnCount : 0;
}

extern "C" auto __wrap_mysql_stmt_bind_param(MYSQL_STMT* stmt, MYSQL_BIND* params)
    -> decltype(mysql_stmt_bind_param(stmt, params)) {
    AsStatement(stmt).params.assign(params, params + __wrap_mysql_stmt_param_count(stmt));
    return scenario == "bind-failure";
}

extern "C" int __wrap_mysql_stmt_execute(MYSQL_STMT* stmt) {
    auto& statement = AsStatement(stmt);
    CheckParameters(statement);
    events += 'e';
    if (scenario == "rollback-after-duplicate") {
        statement.error = ER_DUP_ENTRY;
        return 1;
    }
    return 0;
}

extern "C" unsigned int __wrap_mysql_stmt_errno(MYSQL_STMT* stmt) { return AsStatement(stmt).error; }
extern "C" auto __wrap_mysql_stmt_affected_rows(MYSQL_STMT* stmt) -> decltype(mysql_stmt_affected_rows(stmt)) { return 1; }
extern "C" auto __wrap_mysql_stmt_insert_id(MYSQL_STMT* stmt) -> decltype(mysql_stmt_insert_id(stmt)) { return 71; }

extern "C" auto __wrap_mysql_stmt_bind_result(MYSQL_STMT* stmt, MYSQL_BIND* binds)
    -> decltype(mysql_stmt_bind_result(stmt, binds)) {
    AsStatement(stmt).results.assign(binds, binds + columnCount);
    return false;
}

extern "C" int __wrap_mysql_stmt_fetch(MYSQL_STMT* stmt) {
    auto& statement = AsStatement(stmt);
    if (scenario == "fetch-failure") {
        statement.error = 2013;
        return 1;
    }
    const size_t limit = scenario == "too-many-rows" ? 1025 : 1;
    if (scenario == "no-rows" || statement.nextRow == limit) {
        return MYSQL_NO_DATA;
    }
    ++statement.nextRow;
    bool truncated = false;
    for (unsigned int i = 0; i < columnCount; ++i) {
        truncated = FillColumn(statement.results.at(i), i) || truncated;
    }
    return truncated ? MYSQL_DATA_TRUNCATED : 0;
}

extern "C" int __wrap_mysql_stmt_fetch_column(MYSQL_STMT*, MYSQL_BIND* bind, unsigned int column,
                                              unsigned long offset) {
    Require(column == 3 && offset == 0, "Unexpected column refetch");
    return FillColumn(*bind, column) ? 1 : 0;
}

extern "C" auto __wrap_mysql_stmt_close(MYSQL_STMT* stmt) -> decltype(mysql_stmt_close(stmt)) {
    auto& statement = AsStatement(stmt);
    assert(statement.connection->statementOpen);
    statement.connection->statementOpen = false;
    --statementCount;
    events += 'c';
    delete &statement;
    return scenario == "statement-close-failure";
}

int main(int argc, char* argv[]) {
    if (argc == 2 && string_view(argv[1]) == "--list") {
        for (const auto& test : cases) {
            cout << test.name << '\n';
        }
        return 0;
    }
    if (argc != 3) {
        return 2;
    }
    try {
        scenario = argv[1];
        const auto test = ranges::find_if(cases, [](const Case& item) { return item.name == scenario; });
        Require(test != end(cases), "Unknown test case");
        const bool useDatabase = scenario != "services" && scenario != "unavailable";
        const LogDirectory log(scenario == "services" || scenario == "rollback-after-duplicate");
        auto* pool = SqlConnPool::Instance();
        if (useDatabase) {
            pool->Init("localhost", 3306, "test", "", "tinyweb_test", 1);
        }
        const auto module = Module::Load(filesystem::absolute(argv[2]).string());
        const auto request = ParsePluginRequest("GET /api/version?" + string(test->query) + " HTTP/1.1\r\n\r\n");
        bool failed = false;
        try {
            const auto result = module->Handle(request);
            Require(result.status == 200 && result.body == "ok\n", "Plugin did not finish its case");
        } catch (const runtime_error& error) {
            failed = true;
            const string_view expected = scenario == "unclosed-transaction"
                ? "Plugin left a database transaction open" : "Plugin handle failed";
            Require(string_view(error.what()) == expected, "Unexpected plugin failure: " + string(error.what()));
        }
        Require(failed == test->fails, "Unexpected success or failure");
        Require(events == test->expectedEvents, "Unexpected MySQL sequence: " + events);
        const int idle = useDatabase && !test->closesConnection ? 1 : 0;
        Require(statementCount == 0 && pool->GetFreeConnCnt() == idle && connectionCount == idle,
                "Statement or connection was not released correctly");
        if (scenario == "services") {
            const string output = log.Read();
            Require(output.find("Plugin: F02 log 100% %s") != string::npos &&
                    output.find("filtered debug message") == string::npos &&
                    output.find("extra bytes") == string::npos, "Log level or length contract failed");
        }
        if (scenario == "rollback-after-duplicate") {
            const string output = log.Read();
            Require(output.find("execute statement failed (1062)") != string::npos &&
                    output.find("hostservices_test") == string::npos && output.find("F02's sample") == string::npos,
                    "SQL error log exposes statement or parameter data");
        }
        pool->ClosePool();
        Require(connectionCount == 0, "Connection pool failed to release the idle connection");
        cout << "PASS host services " << scenario << '\n';
        return 0;
    } catch (const exception& error) {
        cerr << "FAIL host services " << scenario << ": " << error.what() << '\n';
        return 1;
    }
}
