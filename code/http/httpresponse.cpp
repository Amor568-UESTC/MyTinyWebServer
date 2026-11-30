#include"httpresponse.h"

#include <cerrno>
#include <algorithm>
#include <linux/openat2.h>
#include <stdexcept>
#include <sys/syscall.h>

using namespace std;

const unordered_map<std::string,std::string> HttpResponse::SUFFIX_TYPE=
{
    { ".html",  "text/html" },
    { ".xml",   "text/xml" },
    { ".xhtml", "application/xhtml+xml" },
    { ".txt",   "text/plain" },
    { ".rtf",   "application/rtf" },
    { ".pdf",   "application/pdf" },
    { ".word",  "application/nsword" },
    { ".png",   "image/png" },
    { ".gif",   "image/gif" },
    { ".jpg",   "image/jpeg" },
    { ".jpeg",  "image/jpeg" },
    { ".au",    "audio/basic" },
    { ".mpeg",  "video/mpeg" },
    { ".mpg",   "video/mpeg" },
    { ".avi",   "video/x-msvideo" },
    { ".gz",    "application/x-gzip" },
    { ".tar",   "application/x-tar" },
    { ".css",   "text/css "},
    { ".js",    "text/javascript "},
};

const unordered_map<int,std::string> HttpResponse::CODE_STATUS=
{
    {200, "OK"},
    {201, "Created"},
    {204, "No Content"},
    {205, "Reset Content"},
    {302, "Found"},
    {303, "See Other"},
    {304, "Not Modified"},
    {400, "Bad Request"},
    {401, "Unauthorized"},
    {403, "Forbidden"},
    {404, "Not Found"},
    {405, "Method Not Allowed"},
    {409, "Conflict"},
    {500, "Internal Server Error"},
};

const unordered_map<int,std::string> HttpResponse::CODE_PATH=
{
    {400,"/400.html"},
    {403,"/403.html"},
    {404,"/404.html"},
};

void HttpResponse::AddStateLine_(Buffer& buff)
{
    if (code_ < 200 || code_ > 599) {
        code_ = 400;
    }
    const auto status = CODE_STATUS.find(code_);
    //原因短语可省略,状态码后的空格仍需保留
    buff.Append("HTTP/1.1 " + to_string(code_) + " ");
    if (status != CODE_STATUS.end()) {
        buff.Append(status->second);
    }
    buff.Append("\r\n");
}

void HttpResponse::AddHeader_(Buffer& buff, const string& contentType, span<const HttpHeader> headers)
{
    buff.Append(isKeepAlive_ ? "Connection: keep-alive\r\n" : "Connection: close\r\n");
    if (!contentType.empty()) {
        buff.Append("Content-type: " + contentType + "\r\n");
    }
    for (const auto& [name, value] : headers) {
        buff.Append(name + ": " + value + "\r\n");
    }
}

void HttpResponse::EndHeaders_(Buffer& buff, size_t length) {
    if (code_ != 204 && code_ != 304) {
        buff.Append("Content-length: " + to_string(code_ == 205 ? 0 : length) + "\r\n");
    }
    buff.Append("\r\n");
}

void HttpResponse::AddTextBody_(Buffer& buff, const string& body, bool headOnly) {
    EndHeaders_(buff, body.size());
    if (!headOnly && !IsBodylessStatus(code_)) {
        buff.Append(body);
    }
}

int HttpResponse::OpenFile_() const {
    if (path_.empty() || path_.front() != '/' ||
        path_.find('\0') != string::npos) {
        errno = EINVAL;
        return -1;
    }

    int rootFd = open(srcDir_.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (rootFd < 0) {
        return -1;
    }

    struct open_how how{};
    how.flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK;
    how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS;

    //去掉URL开头的"/",相对于资源目录打开
    int fd = static_cast<int>(
        syscall(SYS_openat2, rootFd, path_.c_str() + 1, &how, sizeof(how))
    );

    //先保存错误码,避免后面close覆盖
    int saveErrno = errno;
    close(rootFd);
    if (fd < 0) {
        errno = saveErrno;
    }
    return fd;
}

int HttpResponse::OpenReadableFile_(int& errorCode) {
    const int srcFd = OpenFile_();
    if (srcFd < 0) {
        switch (errno) {
            case EXDEV:
            case ELOOP:
            case EACCES:
            case EPERM:
                errorCode = 403;
                break;
            case EINVAL:
                errorCode = 400;
                break;
            default:
                errorCode = 404;
                break;
        }
        return -1;
    }
    if (fstat(srcFd, &mmFileStat_) < 0 || !S_ISREG(mmFileStat_.st_mode)) {
        errorCode = 404;
    } else if (!(mmFileStat_.st_mode & S_IROTH)) {
        errorCode = 403;
    } else {
        return srcFd;
    }
    close(srcFd);
    mmFileStat_ = {};
    return -1;
}

bool HttpResponse::MapFile_(int srcFd) {
    if (mmFileStat_.st_size == 0) {
        close(srcFd);
        return true;
    }

    //文件映射到内存
    void* mmRet = mmap(nullptr, mmFileStat_.st_size, PROT_READ, MAP_PRIVATE, srcFd, 0);
    close(srcFd);
    if (mmRet == MAP_FAILED) { //使用MAP_FAILED来判断
        mmFile_ = nullptr;
        mmFileStat_ = {};
        code_ = 500;
        return false;
    }

    mmFile_ = static_cast<char*>(mmRet);
    return true;
}

std::string HttpResponse::GetFileType_()
{
    string::size_type idx=path_.find_last_of('.');
    if(idx==string::npos) return "text/plain";
    string suffix=path_.substr(idx);
    if(SUFFIX_TYPE.count(suffix))
        return SUFFIX_TYPE.find(suffix)->second;
    return "text/plain";
}

HttpResponse::HttpResponse()
{
    code_=-1;
    path_=srcDir_="";
    isKeepAlive_=0;
    mmFile_=nullptr;
    mmFileStat_={0};
}

HttpResponse::~HttpResponse() { UnmapFile();}

void HttpResponse::Init(const string& srcDir, const string& path, bool isKeepAlive, int code)
{
    assert(srcDir!="");
    UnmapFile(); //释放旧映射
    code_=code;
    isKeepAlive_=isKeepAlive;
    path_=path;
    srcDir_=srcDir;
    mmFileStat_ = {};
}

void HttpResponse::MakeResponse(Buffer& buff, const string& contentType,
                                span<const HttpHeader> headers, bool headOnly)
{
    if (IsBodylessStatus(code_)) {
        AddStateLine_(buff);
        AddHeader_(buff, contentType, headers);
        EndHeaders_(buff, 0);
        return;
    }

    int fileError = 0;
    int srcFd = OpenReadableFile_(fileError);
    const bool requestedFileReady = srcFd >= 0;
    if (requestedFileReady) {
        if (code_ == -1) {
            code_ = 200;
        }
    } else {
        if (code_ < 400) {
            code_ = fileError;
        }
        const auto errorPage = CODE_PATH.find(code_);
        if (errorPage != CODE_PATH.end()) {
            path_ = errorPage->second;
            srcFd = OpenReadableFile_(fileError);
        }
    }

    bool fileReady = srcFd >= 0;
    const size_t length = fileReady ? FileLen() : 0;
    if (fileReady) {
        if (headOnly) {
            //HEAD只需文件大小,无需映射供发送
            close(srcFd);
            mmFileStat_ = {};
        } else {
            fileReady = MapFile_(srcFd);
        }
    }

    AddStateLine_(buff);
    if (!fileReady) {
        AddHeader_(buff, "text/html; charset=utf-8", {});
        ErrorContent(buff, code_ == 500 ? "File mapping failed!" : "File unavailable!", headOnly);
        return;
    }
    if (requestedFileReady) {
        AddHeader_(buff, contentType.empty() ? GetFileType_() : contentType, headers);
    } else {
        AddHeader_(buff, GetFileType_(), {});
    }
    EndHeaders_(buff, length);
}

void HttpResponse::MakeTextResponse(Buffer& buff, const string& body, const string& contentType,
                                    bool isKeepAlive, int code, span<const HttpHeader> headers, bool headOnly)
{
    if ((contentType.empty() && !IsBodylessStatus(code)) ||
        any_of(contentType.begin(), contentType.end(), [](unsigned char c) {
            return c < 0x20 || c == 0x7f;
        })) {
        throw invalid_argument("Invalid response content type");
    }
    UnmapFile();
    mmFileStat_ = {};
    path_.clear();
    srcDir_.clear();
    code_ = code;
    isKeepAlive_ = isKeepAlive;
    AddStateLine_(buff);
    AddHeader_(buff, contentType, headers);
    AddTextBody_(buff, body, headOnly);
}

void HttpResponse::UnmapFile()
{
    if(mmFile_)
    {
        munmap(mmFile_,mmFileStat_.st_size);
        mmFile_=nullptr;
    }
}

char* HttpResponse::File() { return mmFile_;}

size_t HttpResponse::FileLen() const { return mmFileStat_.st_size;}

void HttpResponse::ErrorContent(Buffer& buff, string message, bool headOnly)
{
    string body;
    string status;
    body+="<html><title>Error</title>";
    body+="<body bgcolor=\"ffffff\">";
    if(CODE_STATUS.count(code_))
        status=CODE_STATUS.find(code_)->second;
    else
        status="Error";
    body+=to_string(code_)+" : "+status+"\n";
    body+="<p>"+message+"</p>";
    body+="<hr><em>MyTinyWebServer</em></body></html>";
    AddTextBody_(buff, body, headOnly);
}
