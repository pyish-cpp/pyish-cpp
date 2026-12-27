// pyish's httpx. The models are checked against what httpx 0.29 gives for the same input;
// the client runs against tests/server.py, a local HTTP/1.1 server.
#include <pyish/httpx.h>

#include <json.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace pyish {
namespace {

using namespace std::string_literals;

// ——— The test server ———

class Server {
public:
    Server() {
        int to_child[2], from_child[2];
        if (pipe(to_child) != 0 || pipe(from_child) != 0) throw std::runtime_error("pipe");
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, to_child[0], 0);
        posix_spawn_file_actions_adddup2(&actions, from_child[1], 1);
        posix_spawn_file_actions_addclose(&actions, to_child[1]);
        posix_spawn_file_actions_addclose(&actions, from_child[0]);
        const char* argv[] = {PYISH_PYTHON, "-I", PYISH_TEST_SERVER, nullptr};
        if (posix_spawn(&pid_, PYISH_PYTHON, &actions, nullptr, const_cast<char**>(argv), environ) != 0) {
            throw std::runtime_error("spawn");
        }
        posix_spawn_file_actions_destroy(&actions);
        close(to_child[0]);
        close(from_child[1]);
        stdin_ = to_child[1];
        FILE* out = fdopen(from_child[0], "r");
        char line[64] = {};
        if (!fgets(line, sizeof line, out)) throw std::runtime_error("no port");
        port_ = std::stoi(line);
        fclose(out);
    }
    ~Server() {
        close(stdin_);
        int status = 0;
        waitpid(pid_, &status, 0);
    }
    std::string url(const std::string& path) const { return "http://127.0.0.1:" + std::to_string(port_) + path; }
    int port() const { return port_; }

private:
    pid_t pid_ = 0;
    int stdin_ = -1;
    int port_ = 0;
};

Server& server() {
    static Server s;
    return s;
}

std::string echo_header(const AnyObject& echo, const std::string& name) {
    const List& headers = echo.as<Dict>().at("headers").as<List>();
    for (const AnyObject& h : headers) {
        const List& pair = h.as<List>();
        if (pair.at(0).as<str>().lower() == str(name).lower()) return pair.at(1).as<str>().utf8();
    }
    return "<missing>";
}

std::vector<std::string> echo_header_names(const AnyObject& echo) {
    std::vector<std::string> out;
    for (const AnyObject& h : echo.as<Dict>().at("headers").as<List>()) out.push_back(h.as<List>().at(0).as<str>().utf8());
    return out;
}

// ——— URL ———

TEST(HttpxURL, ParsesAndNormalizes) {
    httpx::URL url("HTTPS://jo%40email.com:a%20secret@müller.de:1234/pa%20th?search=ab#anchorlink");
    EXPECT_EQ(url.scheme(), str("https"));
    EXPECT_EQ(url.username(), str("jo@email.com"));
    EXPECT_EQ(url.password(), str("a secret"));
    EXPECT_EQ(url.userinfo(), Bytes("jo%40email.com:a%20secret"s));
    EXPECT_EQ(url.host(), str("müller.de"));
    EXPECT_EQ(url.raw_host(), Bytes("xn--mller-kva.de"s));
    EXPECT_EQ(url.port(), 1234);
    EXPECT_EQ(url.netloc(), Bytes("xn--mller-kva.de:1234"s));
    EXPECT_EQ(url.path(), str("/pa th"));
    EXPECT_EQ(url.query(), Bytes("search=ab"s));
    EXPECT_EQ(url.raw_path(), Bytes("/pa%20th?search=ab"s));
    EXPECT_EQ(url.fragment(), str("anchorlink"));
    EXPECT_EQ(url.__repr__(), str(R"(URL("https://jo%40email.com:[secure]@xn--mller-kva.de:1234/pa%20th?search=ab#anchorlink"))"));

    EXPECT_EQ(httpx::URL("http://example.com:80"), httpx::URL("http://example.com"));
    EXPECT_EQ(httpx::URL("http://example.com:80").port(), std::nullopt);
    EXPECT_EQ(httpx::URL("http://xn--fiqs8s.icom.museum").host(), str("中国.icom.museum"));
    EXPECT_EQ(httpx::URL("https://[::ffff:192.168.0.1]").host(), str("::ffff:192.168.0.1"));
    EXPECT_EQ(httpx::URL("http://example.com/a/./b/../c").__str__(), str("http://example.com/a/c"));
    EXPECT_EQ(httpx::URL("http://example.com/a b?x=<y>").__str__(), str("http://example.com/a%20b?x=%3Cy%3E"));
    EXPECT_TRUE(httpx::URL("/relative").is_relative_url());
    EXPECT_EQ(httpx::URL("https://www.example.com/test").join("/new/path"), httpx::URL("https://www.example.com/new/path"));
}

TEST(HttpxURL, RejectsWhatHttpxRejects) {
    EXPECT_THROW(httpx::URL("http://exa mple.com\n"), httpx::InvalidURL);
    EXPECT_THROW(httpx::URL("http://example.com:abc"), httpx::InvalidURL);
    EXPECT_THROW(httpx::URL("http://[::1"), httpx::InvalidURL);
    EXPECT_THROW(httpx::URL("http://256.1.1.1"), httpx::InvalidURL);
    EXPECT_THROW(httpx::URL("", {.path = str("//x")}), httpx::InvalidURL);  // a relative path can't start //
    try {
        httpx::URL("http://x/\tpath");
        FAIL();
    } catch (const httpx::InvalidURL& e) {
        EXPECT_STREQ(e.what(), "Invalid non-printable ASCII character in URL, '\\t' at position 9.");
    }
}

TEST(HttpxURL, CopyAndParams) {
    httpx::URL url("https://example.com/search?q=1");
    EXPECT_EQ(url.copy_with({.path = str("/other")}).__str__(), str("https://example.com/other?q=1"));
    EXPECT_EQ(url.copy_add_param("q", 2).__str__(), str("https://example.com/search?q=1&q=2"));
    EXPECT_EQ(url.copy_set_param("page", true).__str__(), str("https://example.com/search?q=1&page=true"));
    EXPECT_EQ(url.copy_remove_param("q").__str__(), str("https://example.com/search"));
    EXPECT_EQ(url.copy_with({.username = str("a@b"), .password = str("p w")}).__str__(),
              str("https://a%40b:p%20w@example.com/search?q=1"));
}

// ——— QueryParams, Headers ———

TEST(HttpxModels, QueryParams) {
    httpx::QueryParams q("a=123&a=456&b=789");
    EXPECT_EQ(q.get("a"), str("123"));
    EXPECT_EQ(q.get_list("a"), (std::vector<str>{"123", "456"}));
    EXPECT_EQ(q.keys(), (std::vector<str>{"a", "b"}));
    EXPECT_EQ(q.__repr__(), str(R"(QueryParams("a=123&a=456&b=789"))"));
    EXPECT_EQ(q.merge({{"a", "x"}, {"c", "y z"}}).__str__(), str("a=x&b=789&c=y+z"));
    EXPECT_EQ(httpx::QueryParams({{"n", 1}, {"f", false}, {"none", AnyObject()}}).__str__(), str("n=1&f=false&none="));
    EXPECT_EQ(httpx::QueryParams("a=1&b=2"), httpx::QueryParams("b=2&a=1"));
    EXPECT_THROW(q["missing"], KeyError);
}

TEST(HttpxModels, Headers) {
    httpx::Headers h{{"Content-Type", "text/plain"}, {"Set-Cookie", "a=1"}, {"set-cookie", "b=2"}};
    EXPECT_EQ(h[str("content-type")], str("text/plain"));
    EXPECT_EQ(h[str("SET-COOKIE")], str("a=1, b=2"));
    EXPECT_EQ(h.get_list("set-cookie"), (std::vector<str>{"a=1", "b=2"}));
    EXPECT_EQ(h.keys(), (std::vector<str>{"content-type", "set-cookie"}));
    EXPECT_EQ(h.size(), 3u);
    EXPECT_EQ(h.__repr__(), str(R"(Headers([("content-type", "text/plain"), ("set-cookie", "a=1"), ("set-cookie", "b=2")]))"));
    h.set("Set-Cookie", "c=3");
    EXPECT_EQ(h.get_list("set-cookie"), (std::vector<str>{"c=3"}));
    EXPECT_EQ(httpx::Headers({{"a", "1"}, {"Authorization", "x"}}).__repr__(),
              str(R"(Headers({"a": "1", "authorization": "[secure]"}))"));
    EXPECT_THROW(httpx::Headers({{"x", "é"}}), UnicodeEncodeError);
    EXPECT_EQ(httpx::Headers::from_raw({{"X", "caf\xc3\xa9"}}).encoding(), str("utf-8"));
    EXPECT_EQ(httpx::Headers::from_raw({{"X", "caf\xe9"}})[str("x")], str("café"));
}

TEST(HttpxModels, RequestHeadersAndBody) {
    httpx::Request get("get", "http://x:8080/a");
    EXPECT_EQ(get.method, str("GET"));
    EXPECT_EQ(get.headers.__repr__(), str(R"(Headers({"host": "x:8080"}))"));
    httpx::Request post("POST", "http://x/a", {.json = Dict{{"a", 1}, {"é", List{1.5, AnyObject()}}}});
    EXPECT_EQ(post.headers.__repr__(), str(R"(Headers({"host": "x", "content-length": "23", "content-type": "application/json"}))"));
    EXPECT_EQ(std::string(post.body()), "{\"a\":1,\"é\":[1.5,null]}");
    httpx::Request form("POST", "http://x/", {.data = Dict{{"a", "1 2"}, {"b", List{"x", "y"}}}});
    EXPECT_EQ(std::string(form.body()), "a=1+2&b=x&b=y");
    EXPECT_EQ(form.headers[str("content-type")], str("application/x-www-form-urlencoded"));
    httpx::Request empty("POST", "http://x/");
    EXPECT_EQ(empty.headers[str("content-length")], str("0"));
    // params= replaces the URL's query, as in httpx.
    EXPECT_EQ(httpx::Request("GET", "http://x/?a=1", {.params = httpx::QueryParams{{"b", 2}}}).url.__str__(), str("http://x/?b=2"));
    EXPECT_EQ(get.__repr__(), str(R"(<Request("GET", "http://x:8080/a")>)"));
}

TEST(HttpxModels, Responses) {
    httpx::Request request("GET", "https://example.org/x");
    httpx::Response ok(200, {.json = Dict{{"k", "v"}}, .request = &request});
    EXPECT_EQ(ok.json().as<Dict>().at("k").as<str>(), str("v"));
    EXPECT_EQ(ok.headers()[str("content-type")], str("application/json"));
    EXPECT_EQ(&ok.raise_for_status(), &ok);
    EXPECT_EQ(ok.__repr__(), str("<Response [200 OK]>"));

    httpx::Response missing(404, {.request = &request});
    try {
        missing.raise_for_status();
        FAIL();
    } catch (const httpx::HTTPStatusError& e) {
        EXPECT_STREQ(e.what(),
                     "Client error '404 Not Found' for url 'https://example.org/x'\n"
                     "For more information check: https://developer.mozilla.org/en-US/docs/Web/HTTP/Status/404");
        EXPECT_EQ(e.response().status_code(), 404);
    }
    httpx::Response moved(301, {.headers = {{"Location", "/y"}}, .request = &request});
    try {
        moved.raise_for_status();
        FAIL();
    } catch (const httpx::HTTPStatusError& e) {
        EXPECT_NE(std::string(e.what()).find("Redirect location: '/y'"), std::string::npos);
    }

    httpx::Response latin(200, {.headers = {{"Content-Type", "text/plain; charset=ISO-8859-1"}},
                                .content = Bytes("caf\xe9"s)});
    EXPECT_EQ(latin.encoding(), str("iso-8859-1"));
    EXPECT_EQ(latin.text(), str("café"));
    httpx::Response bad(200, {.content = Bytes("caf\xe9"s)});
    EXPECT_EQ(bad.text(), str("caf\xef\xbf\xbd"));  // utf-8 with errors="replace"
    EXPECT_EQ(httpx::Response(299).reason_phrase(), str(""));
    EXPECT_THROW(httpx::Response(200).raise_for_status(), RuntimeError);
}

// ——— The client, against tests/server.py ———

TEST(HttpxClient, GetSendsHttpxHeaders) {
    httpx::Response r = httpx::get(server().url("/echo?q=1"), {.params = {{"x", "y z"}}});
    EXPECT_EQ(r.status_code(), 200);
    EXPECT_EQ(r.http_version(), str("HTTP/1.1"));
    const AnyObject echo = r.json();
    EXPECT_EQ(echo.as<Dict>().at("path").as<str>(), str("/echo?x=y+z"));
    EXPECT_EQ(echo_header_names(echo), (std::vector<std::string>{"Host", "Accept", "Accept-Encoding", "Connection", "User-Agent"}));
    EXPECT_EQ(echo_header(echo, "Host"), "127.0.0.1:" + std::to_string(server().port()));
    EXPECT_EQ(echo_header(echo, "Accept"), "*/*");
    EXPECT_EQ(echo_header(echo, "Connection"), "keep-alive");
    EXPECT_EQ(r.url(), httpx::URL(server().url("/echo?x=y+z")));
    EXPECT_GT(r.elapsed().count(), 0.0);
}

TEST(HttpxClient, PostBodies) {
    httpx::Client client({.base_url = server().url("")});
    AnyObject echo = client.post("/echo", {.json = Dict{{"a", List{1, 2}}}}).json();
    EXPECT_EQ(echo.as<Dict>().at("method").as<str>(), str("POST"));
    EXPECT_EQ(echo.as<Dict>().at("body").as<str>(), str("{\"a\":[1,2]}"));
    EXPECT_EQ(echo_header(echo, "Content-Type"), "application/json");
    EXPECT_EQ(echo_header(echo, "Content-Length"), "11");

    echo = client.put("/echo", {.content = "raw text"}).json();
    EXPECT_EQ(echo.as<Dict>().at("method").as<str>(), str("PUT"));
    EXPECT_EQ(echo.as<Dict>().at("body").as<str>(), str("raw text"));
    EXPECT_EQ(echo_header(echo, "Content-Type"), "<missing>");

    echo = client.patch("/echo", {.data = Dict{{"k", "v w"}}}).json();
    EXPECT_EQ(echo.as<Dict>().at("body").as<str>(), str("k=v+w"));

    echo = client.post("/echo").json();
    EXPECT_EQ(echo_header(echo, "Content-Length"), "0");

    std::string big(1 << 20, 'b');
    echo = client.post("/echo", {.content = httpx::Content::from_bytes(big)}).json();
    EXPECT_EQ(echo.as<Dict>().at("body").as<str>().utf8_ref().size(), big.size());
    EXPECT_EQ(echo_header(echo, "Expect"), "<missing>");

    echo = client.delete_("/echo").json();
    EXPECT_EQ(echo.as<Dict>().at("method").as<str>(), str("DELETE"));
    httpx::Response head = client.head("/bytes/100");
    EXPECT_EQ(head.headers()[str("content-length")], str("100"));
    EXPECT_EQ(head.content().size(), 0u);
}

TEST(HttpxClient, Redirects) {
    httpx::Client client;
    httpx::Response r = client.get(server().url("/redirect/3"));
    EXPECT_EQ(r.status_code(), 302);
    EXPECT_TRUE(r.next_request().has_value());
    EXPECT_EQ(r.next_request()->url, httpx::URL(server().url("/redirect/2")));

    r = client.get(server().url("/redirect/3"), {.follow_redirects = true});
    EXPECT_EQ(r.status_code(), 200);
    EXPECT_EQ(r.text(), str("done"));
    ASSERT_EQ(r.history().size(), 3u);
    EXPECT_EQ(r.history()[0].url(), httpx::URL(server().url("/redirect/3")));
    EXPECT_EQ(r.url(), httpx::URL(server().url("/redirect/0")));

    httpx::Client limited({.follow_redirects = true, .max_redirects = 2});
    EXPECT_THROW(limited.get(server().url("/redirect/5")), httpx::TooManyRedirects);

    // 303 turns POST into GET and drops the body; 307 keeps both.
    AnyObject echo = client.post(server().url("/redirect-to?url=/echo&status=303"),
                                 {.content = "body", .follow_redirects = true}).json();
    EXPECT_EQ(echo.as<Dict>().at("method").as<str>(), str("GET"));
    EXPECT_EQ(echo.as<Dict>().at("body").as<str>(), str(""));
    echo = client.post(server().url("/redirect-to?url=/echo&status=307"),
                       {.content = "body", .follow_redirects = true}).json();
    EXPECT_EQ(echo.as<Dict>().at("method").as<str>(), str("POST"));
    EXPECT_EQ(echo.as<Dict>().at("body").as<str>(), str("body"));
}

TEST(HttpxClient, StatusErrors) {
    httpx::Response r = httpx::get(server().url("/status/418"));
    EXPECT_EQ(r.reason_phrase(), str("I'm a Teapot"));  // the server's phrase, as sent
    EXPECT_TRUE(r.is_client_error());
    EXPECT_THROW(r.raise_for_status(), httpx::HTTPStatusError);
    EXPECT_EQ(httpx::get(server().url("/reason")).reason_phrase(), str("Fine Thanks"));
}

TEST(HttpxClient, Timeouts) {
    httpx::Client client({.timeout = httpx::Timeout(0.2)});
    const auto start = std::chrono::steady_clock::now();
    EXPECT_THROW(client.get(server().url("/delay/2")), httpx::ReadTimeout);
    EXPECT_THROW(client.get(server().url("/stall")), httpx::ReadTimeout);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(2));
    EXPECT_EQ(client.get(server().url("/delay/0.05")).text(), str("late"));
    try {
        client.get(server().url("/delay/2"));
    } catch (const httpx::TimeoutException& e) {
        EXPECT_EQ(e.request().url, httpx::URL(server().url("/delay/2")));
    }
}

TEST(HttpxClient, TransportErrors) {
    EXPECT_THROW(httpx::get("http://127.0.0.1:1/"), httpx::ConnectError);
    try {
        httpx::get("ftp://example.com/");
        FAIL();
    } catch (const httpx::UnsupportedProtocol& e) {
        EXPECT_STREQ(e.what(), "Request URL has an unsupported protocol 'ftp://'.");
    }
    EXPECT_THROW(httpx::get("/relative"), httpx::UnsupportedProtocol);
    EXPECT_THROW(httpx::get(server().url("/close")), httpx::RemoteProtocolError);
}

TEST(HttpxClient, DecodingAndText) {
    httpx::Response r = httpx::get(server().url("/gzip"));
    EXPECT_EQ(r.headers()[str("content-encoding")], str("gzip"));
    EXPECT_TRUE(r.json().as<Dict>().at("compressed").as<Bool>().value());
    EXPECT_LT(r.num_bytes_downloaded(), r.content().size());
    EXPECT_EQ(httpx::get(server().url("/charset/latin-1")).text(), str("café"));
    EXPECT_EQ(httpx::get(server().url("/charset/cp1252")).text(), str("café"));
    const Dict links = httpx::get(server().url("/link")).links();
    EXPECT_EQ(links.at("next").as<Dict>().at("url").as<str>(), str("https://api.example.com/p2"));
    EXPECT_EQ(links.at("last").as<Dict>().at("rel").as<str>(), str("last"));
}

TEST(HttpxClient, CookiesPersistInAClient) {
    httpx::Client client;
    client.get(server().url("/set-cookie?session=abc"));
    EXPECT_EQ(client.get(server().url("/cookies")).text(), str("session=abc"));
    EXPECT_EQ(client.get(server().url("/cookies"), {.cookies = {{"extra", "1"}}}).text(), str("session=abc; extra=1"));
    httpx::Client other;
    EXPECT_EQ(other.get(server().url("/cookies")).text(), str(""));
}

TEST(HttpxClient, AuthAndHooks) {
    httpx::Client client({.auth = httpx::BasicAuth{"user", "pass"}});
    std::vector<std::string> seen;
    client.event_hooks().request.push_back([&](httpx::Request& r) { seen.push_back("request " + r.method.utf8()); });
    client.event_hooks().response.push_back([&](httpx::Response& r) { seen.push_back("response " + std::to_string(r.status_code())); });
    AnyObject echo = client.get(server().url("/echo")).json();
    EXPECT_EQ(echo_header(echo, "Authorization"), "Basic dXNlcjpwYXNz");
    EXPECT_EQ(seen, (std::vector<std::string>{"request GET", "response 200"}));
    echo = httpx::get("http://a:b@127.0.0.1:" + std::to_string(server().port()) + "/echo").json();
    EXPECT_EQ(echo_header(echo, "Authorization"), "Basic YTpi");
}

TEST(HttpxClient, MaxResponseBytes) {
    httpx::Client client({.max_response_bytes = 1000});
    auto get = [&](const std::string& path) { return client.get(server().url(path)).content().size(); };
    // The limit itself is allowed, one more byte is not: declared, chunked and compressed.
    EXPECT_EQ(get("/bytes/1000"), 1000u);
    EXPECT_THROW(get("/bytes/1001"), httpx::ResponseTooLarge);
    EXPECT_EQ(get("/chunked/1000"), 1000u);
    EXPECT_THROW(get("/chunked/1001"), httpx::ResponseTooLarge);
    EXPECT_EQ(get("/gzip-zeros/1000"), 1000u);
    EXPECT_THROW(get("/gzip-zeros/1001"), httpx::ResponseTooLarge);
    EXPECT_THROW(get("/gzip-zeros/50000000"), httpx::ResponseTooLarge);

    // Lengths of bodies that are not sent do not count.
    EXPECT_EQ(client.head(server().url("/bytes/5000")).headers()[str("content-length")], str("5000"));
    EXPECT_EQ(client.get(server().url("/not-modified")).status_code(), 304);

    // A request's limit replaces the client's; the client's can be changed.
    EXPECT_EQ(client.get(server().url("/bytes/5000"), {.max_response_bytes = 5000}).content().size(), 5000u);
    EXPECT_THROW(client.get(server().url("/bytes/11"), {.max_response_bytes = 10}), httpx::ResponseTooLarge);
    EXPECT_EQ(client.get(server().url("/bytes/0"), {.max_response_bytes = 0}).content().size(), 0u);
    EXPECT_THROW(client.get(server().url("/chunked/1"), {.max_response_bytes = 0}), httpx::ResponseTooLarge);
    // A gzip file is longer than the few bytes in it; the decoded size is what counts.
    EXPECT_EQ(client.get(server().url("/gzip-zeros/3"), {.max_response_bytes = 3}).content().size(), 3u);
    EXPECT_THROW(client.send(httpx::Request("GET", server().url("/bytes/1001"))), httpx::ResponseTooLarge);
    EXPECT_THROW(client.send(client.build_request("GET", server().url("/bytes/11"), {.max_response_bytes = 10})),
                 httpx::ResponseTooLarge);
    client.max_response_bytes() = std::nullopt;
    EXPECT_EQ(get("/bytes/5000"), 5000u);
    EXPECT_THROW(httpx::get(server().url("/bytes/11"), {.max_response_bytes = 10}), httpx::ResponseTooLarge);
    EXPECT_EQ(httpx::get(server().url("/bytes/11")).content().size(), 11u);
}

TEST(HttpxClient, ResponseTooLargeIsNotATransportError) {
    httpx::Client client({.max_response_bytes = 1000});
    try {
        client.post(server().url("/bytes/1001"), {.json = Dict{{"a", 1}}});
        FAIL();
    } catch (const httpx::TransportError&) {
        FAIL();
    } catch (const httpx::RequestError& e) {
        EXPECT_NE(dynamic_cast<const httpx::ResponseTooLarge*>(&e), nullptr);
        EXPECT_STREQ(e.what(), "Response body is larger than max_response_bytes (1000 bytes).");
        EXPECT_EQ(e.request().url, httpx::URL(server().url("/bytes/1001")));
    }
}

TEST(HttpxClient, MaxResponseBytesStopsTheTransfer) {
    httpx::Client client({.max_response_bytes = 100000});
    // Raised from the headers: this server sends no body, and answers nothing more for 3 s.
    const auto start = std::chrono::steady_clock::now();
    EXPECT_THROW(client.get(server().url("/declare/100001")), httpx::ResponseTooLarge);
    EXPECT_THROW(client.get(server().url("/declare/99999999999999999999999")), httpx::ResponseTooLarge);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(1));
    // The server of an endless body is hung up on, after what the socket buffers held.
    EXPECT_THROW(client.get(server().url("/flood")), httpx::ResponseTooLarge);
    EXPECT_LT(std::stoul(client.get(server().url("/flooded")).text().utf8()), 32u << 20);
}

TEST(HttpxClient, MaxResponseBytesAndConnections) {
    httpx::Client client({.max_response_bytes = 1000});
    auto port = [&] { return client.get(server().url("/client-port")).text().utf8(); };
    const std::string first = port();
    EXPECT_EQ(port(), first);  // kept alive
    for (const char* path : {"/bytes/200000", "/chunked/200000", "/gzip-zeros/5000000"}) {
        const std::string before = port();
        EXPECT_THROW(client.get(server().url(path)), httpx::ResponseTooLarge);
        const std::string after = port();  // a whole, right answer, on a new connection
        EXPECT_NE(after, before) << path;
        EXPECT_EQ(port(), after);
    }
}

TEST(HttpxClient, MaxResponseBytesAndRedirects) {
    httpx::Client client({.follow_redirects = true, .max_response_bytes = 1000});
    EXPECT_EQ(client.get(server().url("/big-redirect/1000")).text(), str("done"));
    EXPECT_THROW(client.get(server().url("/big-redirect/1001")), httpx::ResponseTooLarge);
    // The request's limit goes with it to where it is redirected.
    EXPECT_THROW(client.get(server().url("/redirect-to?url=/bytes/11"), {.max_response_bytes = 10}), httpx::ResponseTooLarge);
}

TEST(HttpxClient, MaxResponseBytesAmongThreads) {
    httpx::Client client({.max_response_bytes = 1000});
    std::atomic<int> right{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i) {
        threads.emplace_back([&, i] {
            for (int k = 0; k < 20; ++k) {
                const bool big = (i + k) % 2 == 0;
                try {
                    right += client.get(server().url(big ? "/chunked/50000" : "/chunked/900")).content().size() == 900 && !big;
                } catch (const httpx::ResponseTooLarge&) {
                    right += big;
                }
            }
        });
    }
    for (auto& t : threads) t.join();
    EXPECT_EQ(right.load(), 8 * 20);
}

TEST(HttpxClient, ThreadsShareAClient) {
    httpx::Client client;
    std::atomic<int> ok{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 16; ++i) {
        threads.emplace_back([&, i] {
            for (int k = 0; k < 20; ++k) {
                httpx::Response r = client.get(server().url("/echo?t=" + std::to_string(i) + "&k=" + std::to_string(k)));
                if (r.json().as<Dict>().at("path").as<str>() ==
                    str("/echo?t=" + std::to_string(i) + "&k=" + std::to_string(k))) {
                    ++ok;
                }
            }
        });
    }
    for (auto& t : threads) t.join();
    EXPECT_EQ(ok.load(), 16 * 20);
}

// ——— AsyncClient ———

asyncio::Coroutine<int> fetch_many(int n) {
    httpx::AsyncClient client;
    std::vector<asyncio::Coroutine<httpx::Response>> calls;
    for (int i = 0; i < n; ++i) calls.push_back(client.get(server().url("/delay/0.1?i=" + std::to_string(i))));
    std::vector<httpx::Response> responses = co_await asyncio::gather(std::move(calls));
    int ok = 0;
    for (const auto& r : responses) ok += r.status_code() == 200;
    co_return ok;
}

TEST(HttpxAsync, ManyRequestsAtOnce) {
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(asyncio::run(fetch_many(100)), 100);
    // 100 requests that each take 0.1 s, concurrently: well under 100 * 0.1 s.
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(3));
}

asyncio::Coroutine<std::string> async_errors() {
    httpx::AsyncClient client({.timeout = httpx::Timeout(0.2)});
    std::string out;
    try {
        co_await client.get(server().url("/delay/2"));
    } catch (const httpx::ReadTimeout&) {
        out += "timeout ";
    }
    try {
        co_await client.get("http://127.0.0.1:1/");
    } catch (const httpx::ConnectError&) {
        out += "connect ";
    }
    // Cancelling the task stops the request.
    auto task = asyncio::create_task(client.get(server().url("/delay/2")));
    co_await asyncio::sleep(0.05);
    task.cancel();
    try {
        co_await task;
    } catch (const asyncio::CancelledError&) {
        out += "cancelled ";
    }
    httpx::Response r = co_await client.post(server().url("/redirect-to?url=/echo&status=307"),
                                              {.json = Dict{{"x", 1}}, .follow_redirects = true});
    out += r.json().as<Dict>().at("body").as<str>().utf8();
    co_return out;
}

TEST(HttpxAsync, ErrorsCancellationAndRedirects) {
    EXPECT_EQ(asyncio::run(async_errors()), "timeout connect cancelled {\"x\":1}");
}

asyncio::Coroutine<std::string> async_max_response_bytes() {
    httpx::AsyncClient client({.max_response_bytes = 1000});
    std::string out;
    for (const char* path : {"/bytes/1001", "/chunked/1001", "/gzip-zeros/1001"}) {
        try {
            co_await client.get(server().url(path));
        } catch (const httpx::ResponseTooLarge&) {
            out += "large ";
        }
    }
    httpx::Response r = co_await client.get(server().url("/chunked/1001"), {.max_response_bytes = 1001});
    co_return out + std::to_string(r.content().size());
}

TEST(HttpxAsync, MaxResponseBytes) {
    EXPECT_EQ(asyncio::run(async_max_response_bytes()), "large large large 1001");
}

// Over the limit in HTTP/2: only that request's stream is reset; the others on the connection,
// and later ones, are unharmed. The server is http2() in tests/server.py.
asyncio::Coroutine<std::string> http2_max_response_bytes() {
    httpx::AsyncClient client({.http1 = false, .http2 = true, .timeout = httpx::Timeout(3.0), .max_response_bytes = 1000});
    auto get = [&]() -> asyncio::Coroutine<std::string> {
        try {
            httpx::Response r = co_await client.get(server().url("/"));
            co_return r.http_version().utf8() + " " + r.text().utf8();
        } catch (const httpx::ResponseTooLarge&) {
            co_return "large";
        } catch (const std::exception& e) {
            co_return e.what();
        }
    };
    std::string out = co_await get();
    std::vector<asyncio::Coroutine<std::string>> calls;
    for (int i = 0; i < 4; ++i) calls.push_back(get());
    for (const std::string& s : co_await asyncio::gather(std::move(calls))) out += ", " + s;
    co_return out + ", " + co_await get();
}

TEST(HttpxAsync, MaxResponseBytesInHttp2) {
    EXPECT_EQ(asyncio::run(http2_max_response_bytes()), "HTTP/2 1, HTTP/2 ok, large, large, HTTP/2 ok, HTTP/2 6, 2 reset");
}

} // namespace
} // namespace pyish
