#include "formurlencoded.h"

#include <algorithm>
#include <utility>

using namespace std;

namespace {
int FromHex(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

bool Decode(string_view encoded, string& decoded) {
    decoded.reserve(encoded.size());
    for (size_t i = 0; i < encoded.size(); ++i) {
        const char c = encoded[i];
        if (c == '+') {
            decoded.push_back(' ');
        } else if (c == '%') {
            if (encoded.size() - i < 3) {
                return false;
            }
            const int high = FromHex(encoded[i + 1]);
            const int low = FromHex(encoded[i + 2]);
            if (high < 0 || low < 0) {
                return false;
            }
            decoded.push_back(static_cast<char>(high * 16 + low));
            i += 2;
        } else {
            decoded.push_back(c);
        }
    }
    return true;
}
} //namespace

bool FormUrlencoded::IsContentType(string_view value) {
    value = value.substr(0, value.find(';'));
    const auto first = value.find_first_not_of(" \t");
    if (first == string_view::npos) {
        return false;
    }
    value = value.substr(first, value.find_last_not_of(" \t") - first + 1);
    return ranges::equal(value, string_view("application/x-www-form-urlencoded"), [](char c, char lower) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
        return c == lower;
    });
}

bool FormUrlencoded::Parse(string_view body, Fields& fields) {
    Fields decoded;
    while (!body.empty()) {
        const auto separator = body.find('&');
        const auto pair = body.substr(0, separator);
        if (!pair.empty()) {
            const auto equals = pair.find('=');
            string key;
            string value;
            const auto encodedValue = equals == string_view::npos ? string_view{} : pair.substr(equals + 1);
            if (!Decode(pair.substr(0, equals), key) || !Decode(encodedValue, value)) {
                return false;
            }
            decoded[move(key)] = move(value);
        }
        if (separator == string_view::npos) {
            break;
        }
        body.remove_prefix(separator + 1);
    }
    fields = move(decoded);
    return true;
}

const string& FormUrlencoded::Get(const Fields& fields, const string& name) {
    static const string empty;
    const auto field = fields.find(name);
    return field == fields.end() ? empty : field->second;
}
