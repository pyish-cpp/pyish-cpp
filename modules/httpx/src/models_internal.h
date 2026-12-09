#pragma once

// What models.cpp, transport.cpp and client.cpp share.
#include <pyish/httpx.h>

#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace pyish::httpx {

struct Response::state {
    int status_code = 200;
    Headers headers;
    std::optional<Request> request;
    std::vector<Response> history;
    std::optional<Request> next_request;
    Bytes content;
    std::string http_version = "HTTP/1.1";
    std::optional<std::string> reason_phrase;  // the server's, if it sent one
    std::optional<std::string> encoding;
    std::optional<str> text;
    std::string default_encoding = "utf-8";
    std::optional<std::chrono::duration<double>> elapsed;
    std::size_t num_bytes_downloaded = 0;
};

namespace detail {

std::optional<std::string> known_encoding(std::string_view name);
str decode_text(std::string_view bytes, std::string_view encoding);
std::optional<std::string> content_type_charset(std::string_view content_type);
std::string json_body(const AnyObject& value);
std::pair<std::string, std::vector<std::pair<std::string, std::string>>> encode_request(
    const std::optional<Content>& content, const Dict& data, const std::optional<AnyObject>& json);
std::string cookie_header(const std::vector<std::pair<str, str>>& cookies);

} // namespace detail

} // namespace pyish::httpx
