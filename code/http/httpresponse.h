#pragma once

#include <span>
#include <string>
#include<unordered_map>
#include<fcntl.h>
#include<unistd.h>
#include<sys/stat.h>
#include<sys/mman.h>

#include"../buffer/buffer.h"
#include"../log/log.h"
#include "httpmessage.h"

class HttpResponse
{
private:
    void AddStateLine_(Buffer& buff);
    void AddHeader_(Buffer& buff, const std::string& contentType, std::span<const HttpHeader> headers);
    void EndHeaders_(Buffer& buff, size_t length);
    void AddTextBody_(Buffer& buff, const std::string& body, bool headOnly);
    int OpenFile_() const;
    int OpenReadableFile_(int& errorCode);
    bool MapFile_(int srcFd);

    std::string GetFileType_();

    int code_;
    bool isKeepAlive_;
    std::string path_;
    std::string srcDir_;
    char* mmFile_;
    struct stat mmFileStat_;

    static const std::unordered_map<std::string,std::string> SUFFIX_TYPE;
    static const std::unordered_map<int,std::string> CODE_STATUS;
    static const std::unordered_map<int,std::string> CODE_PATH;
    
public:
    HttpResponse();
    ~HttpResponse();

    void Init(const std::string& srcDir, const std::string& path, bool isKeepAlive = false, int code = -1);
    void MakeResponse(Buffer& buff, const std::string& contentType = {},
                      std::span<const HttpHeader> headers = {}, bool headOnly = false);
    void MakeTextResponse(Buffer& buff, const std::string& body, const std::string& contentType,
                          bool isKeepAlive, int code = 200, std::span<const HttpHeader> headers = {},
                          bool headOnly = false);
    void UnmapFile();
    char* File();
    size_t FileLen() const;
    void ErrorContent(Buffer& buff, std::string message, bool headOnly = false);
    int Code() const {return code_;}
};
