#pragma once

#include <string>
#include <vector>

#include "../http/httpmessage.h"

//业务结果只描述响应内容,连接和文件资源仍由主程序管理
struct HandlerResult {
    enum class Kind { File, Text };
    static constexpr char defaultContentType[] = "text/plain; charset=utf-8";

    Kind kind = Kind::File;
    int status = 200;
    std::string path;
    std::string body;
    //文件的空类型由宿主根据后缀决定
    std::string contentType;
    std::vector<HttpHeader> headers;
};
