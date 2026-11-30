#pragma once

#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "../buffer/buffer.h"
#include "httpmessage.h"

class HttpRequest
{
public:
    enum PARSE_STATE {
        REQUEST_LINE,
        HEADERS,
        BODY,
        FINISH,
    };

    enum HTTP_CODE {
        NO_REQUEST = 0,
        GET_REQUEST,
        BAD_REQUEST,
        NO_RESOURCE,
        FORBIDDEN_REQUEST,
        FILE_REQUEST,
        INTERNAL_ERROR,
        CLOSED_CONNECT,
    };

private:
    bool ParseRequestLine_(const std::string& line);
    bool ParseHeader_(const std::string& line);
    bool FinishHeadrs_();
    bool ParseBody_(const std::string& body);
    bool ParseFromUrlencoded_();

    PARSE_STATE state_;
    std::string method_;
    std::string target_;
    std::size_t querySeparator_ = std::string::npos;
    std::string version_;
    std::string body_;
    std::vector<HttpHeader> headers_;
    std::unordered_map<std::string, std::string> post_;
    std::size_t contentLength_ = 0;

public:
    HttpRequest() { Init(); }
    ~HttpRequest() = default;

    void Init();

    enum class ParseRes {
        NeedMore,
        Complete,
        BadRequest,
    };
    ParseRes parse(Buffer& buff);

    //解析完成后取得视图,在请求重置前有效,path和query保留原始编码
    const std::string& target() const { return target_; }
    std::string_view path() const;
    std::string_view query() const;
    const std::string& method() const { return method_; }
    std::string version() const;
    const std::string& body() const { return body_; }
    std::span<const HttpHeader> headers() const { return headers_; }
    std::string GetPost(const std::string& key) const;
    std::string GetPost(const char* key) const;
    bool IsFormUrlencoded() const;
    bool IsKeepAlive() const;
};
