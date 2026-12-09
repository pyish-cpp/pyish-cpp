// Sends check_client.py's requests to its server with pyish's httpx and prints what came back.
// Usage: client_harness <base url>; reads lines "<method>\t<path>\t<options as JSON>" and prints
// one JSON result per line (see check_client.py's describe()).
#include <pyish/httpx.h>

#include <json.h>

#include <iostream>
#include <string>

using namespace pyish;

namespace {

AnyObject describe_response(const httpx::Response& r) {
    List headers;
    for (const auto& [k, v] : r.headers().multi_items()) {
        if (k == str("date") || k == str("server")) continue;
        headers.append(List{k, v});
    }
    List history;
    for (const auto& h : r.history()) history.append(List{h.status_code(), h.url().__str__()});
    Dict out;
    out.set(str("status"), r.status_code());
    out.set(str("reason"), r.reason_phrase());
    out.set(str("version"), r.http_version());
    out.set(str("url"), r.url().__str__());
    out.set(str("headers"), headers);
    out.set(str("text"), r.text());
    out.set(str("encoding"), *r.encoding());
    out.set(str("history"), history);
    out.set(str("next"), r.next_request() ? AnyObject(List{r.next_request()->method, r.next_request()->url.__str__()})
                                          : AnyObject());
    out.set(str("is_redirect"), r.is_redirect());
    out.set(str("repr"), r.__repr__());
    return out;
}

// The most derived httpx exception class's name, as Python's type(e).__name__.
std::string error_name(const httpx::HTTPError& e) {
#define PYISH_NAME(cls) if (dynamic_cast<const httpx::cls*>(&e)) return #cls;
    PYISH_NAME(ConnectTimeout) PYISH_NAME(ReadTimeout) PYISH_NAME(WriteTimeout) PYISH_NAME(PoolTimeout)
    PYISH_NAME(ReadError) PYISH_NAME(WriteError) PYISH_NAME(ConnectError) PYISH_NAME(CloseError)
    PYISH_NAME(ProxyError) PYISH_NAME(UnsupportedProtocol) PYISH_NAME(LocalProtocolError)
    PYISH_NAME(RemoteProtocolError) PYISH_NAME(DecodingError) PYISH_NAME(TooManyRedirects)
    PYISH_NAME(HTTPStatusError) PYISH_NAME(TimeoutException) PYISH_NAME(NetworkError) PYISH_NAME(ProtocolError)
    PYISH_NAME(TransportError) PYISH_NAME(RequestError)
#undef PYISH_NAME
    return "HTTPError";
}

AnyObject run(httpx::Client& client, const std::string& method, const std::string& path, const Dict& o) {
    httpx::RequestOptions options;
    if (o.contains("params")) options.params = httpx::QueryParams(o.at("params").as<Dict>());
    if (o.contains("headers")) {
        std::vector<std::pair<str, str>> headers;
        for (const AnyObject& h : o.at("headers").as<List>()) {
            headers.emplace_back(h.as<List>().at(0).as<str>(), h.as<List>().at(1).as<str>());
        }
        options.headers = httpx::Headers(headers);
    }
    if (o.contains("json")) options.json = o.at("json");
    if (o.contains("content")) options.content = o.at("content").as<str>();
    if (o.contains("data")) options.data = o.at("data").as<Dict>();
    if (o.contains("follow")) options.follow_redirects = o.at("follow").as<Bool>().value();
    if (o.contains("auth")) {
        const List& a = o.at("auth").as<List>();
        options.auth = httpx::BasicAuth{a.at(0).as<str>(), a.at(1).as<str>()};
    }
    if (o.contains("timeout")) options.timeout = httpx::Timeout(o.at("timeout").as<Float>().value());
    if (o.contains("cookies")) {
        const Dict& c = o.at("cookies").as<Dict>();
        for (std::size_t i = 0; i < c.size(); ++i) options.cookies.emplace_back(c.key_at(i).value().as<str>(), c.value_at(i).as<str>());
    }
    return describe_response(client.request(str(method), httpx::URL(str(path)), options));
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    httpx::Client client({.base_url = httpx::URL(argv[1])});
    std::string line;
    while (std::getline(std::cin, line)) {
        const std::size_t t1 = line.find('\t');
        const std::size_t t2 = line.find('\t', t1 + 1);
        const std::string method = line.substr(0, t1);
        const std::string path = line.substr(t1 + 1, t2 - t1 - 1);
        const AnyObject options = json::loads(line.substr(t2 + 1));
        AnyObject result;
        try {
            result = run(client, method, path, options.as<Dict>());
        } catch (const httpx::HTTPError& e) {
            Dict err;
            err.set(str("error"), str(error_name(e)));
            result = err;
        } catch (const httpx::InvalidURL&) {
            Dict err;
            err.set(str("error"), str("InvalidURL"));
            result = err;
        }
        std::cout << json::dumps(result).utf8() << '\n' << std::flush;
    }
}
