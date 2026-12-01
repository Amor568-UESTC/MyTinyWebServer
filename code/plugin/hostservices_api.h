#pragma once

#include "plugin_api.h"

#define TINYWEB_LOG_SERVICE_NAME "tinyweb.log"
#define TINYWEB_LOG_SERVICE_VERSION 1u
#define TINYWEB_DB_SERVICE_NAME "tinyweb.db"
#define TINYWEB_DB_SERVICE_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

enum {
    TINYWEB_LOG_DEBUG = 0,
    TINYWEB_LOG_INFO = 1,
    TINYWEB_LOG_WARN = 2,
    TINYWEB_LOG_ERROR = 3,
};

typedef struct {
    uint32_t apiVersion;
    uint32_t structSize;
    //借用消息到本次调用结束.日志关闭或低于阈值时直接返回成功
    int (*write)(uint32_t level, TinywebBytesView message);
} TinywebLogApi;

enum {
    TINYWEB_DB_NULL = 0,
    TINYWEB_DB_INT64 = 1,
    TINYWEB_DB_UINT64 = 2,
    TINYWEB_DB_DOUBLE = 3,
    TINYWEB_DB_TEXT = 4,
    TINYWEB_DB_BYTES = 5,
};

enum {
    TINYWEB_DB_UNAVAILABLE = -3,
    TINYWEB_DB_DUPLICATE_KEY = -4,
};

typedef struct {
    uint32_t type;
    union {
        int64_t integer;
        uint64_t unsignedInteger;
        double real;
        TinywebBytesView bytes;
    } value;
} TinywebDbParam;

typedef struct {
    TinywebBytesView bytes;
    uint32_t isNull;
} TinywebDbCell;

//单行列按SQL顺序提供.字段数据仅在回调内有效,非0返回值终止查询
typedef int (*TinywebDbRowSink)(void* user, const TinywebDbCell* cells, size_t count);

typedef struct {
    uint64_t affectedRows;
    uint64_t insertId;
} TinywebDbUpdateResult;

//context来自本次handle的请求视图.所有数据库调用同步完成
typedef struct {
    uint32_t apiVersion;
    uint32_t structSize;
    //结果列用字节视图表示,SQL NULL与空字节串用isNull区分
    int (*query)(void* context, TinywebBytesView sql, const TinywebDbParam* params,
                 size_t count, TinywebDbRowSink sink, void* user);
    //用于不产生结果集的语句.失败时out清零
    int (*execute)(void* context, TinywebBytesView sql, const TinywebDbParam* params,
                   size_t count, TinywebDbUpdateResult* out);
    //每次请求只能有一项活动事务,须通过这些回调结束
    int (*begin)(void* context);
    int (*commit)(void* context);
    int (*rollback)(void* context);
} TinywebDbApi;

#ifdef __cplusplus
}
#endif
