// pyish's io against Python's behavior. Decoding, newline modes and buffer boundaries are
// compared with CPython exhaustively in tests/differential/check_io.py; these cover the rest.
#include <pyish.h>

#include <gtest/gtest.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace pyish {
namespace {

namespace fs = std::filesystem;

class IoTest : public ::testing::Test {
protected:
    void SetUp() override {
        dir_ = fs::temp_directory_path() / ("pyish_io_" + std::to_string(::getpid()) + "_" +
            ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::create_directories(dir_);
    }
    void TearDown() override { fs::remove_all(dir_); }

    std::string path(const char* name) const { return (dir_ / name).string(); }

    static std::string slurp(const std::string& file) {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream out;
        out << in.rdbuf();
        return out.str();
    }

    static void spit(const std::string& file, const std::string& bytes) {
        std::ofstream(file, std::ios::binary) << bytes;
    }

    fs::path dir_;
};

TEST_F(IoTest, WriteThenReadText) {
    const auto file = path("a.txt");
    {
        auto f = open(file, "w");
        EXPECT_EQ(f.write(str("héllo\n")), 6u);  // characters, as Python returns
        f.writelines(std::vector<str>{str("two\n"), str("three")});
    }
    EXPECT_EQ(slurp(file), "héllo\ntwo\nthree");

    auto f = open(file);
    EXPECT_EQ(f.readline().utf8(), "héllo\n");
    EXPECT_EQ(f.read().utf8(), "two\nthree");
    EXPECT_EQ(f.read().utf8(), "");
    EXPECT_EQ(f.readline().utf8(), "");
}

TEST_F(IoTest, IteratesLines) {
    const auto file = path("lines.txt");
    spit(file, "one\r\ntwo\rthree\nfour");
    std::vector<std::string> lines;
    for (const str& line : open(file)) lines.push_back(line.utf8());
    EXPECT_EQ(lines, (std::vector<std::string>{"one\n", "two\n", "three\n", "four"}));

    auto f = open(file, "r", -1, "utf-8", "strict", std::string_view(""));  // newline=""
    EXPECT_EQ(f.readlines().size(), 4u);
    auto g = open(file);
    EXPECT_EQ(g.__next__().utf8(), "one\n");
    g.read();
    EXPECT_THROW(g.__next__(), StopIteration);
}

TEST_F(IoTest, LongLinesGrowTheBuffer) {
    const auto file = path("long.txt");
    const std::string line(300000, 'x');
    spit(file, line + "\n" + line);
    auto f = open(file, "r", 16);
    EXPECT_EQ(f.readline().utf8(), line + "\n");
    EXPECT_EQ(f.readline().utf8(), line);
}

TEST_F(IoTest, OpenErrorsMatchPython) {
    const auto missing = path("missing.txt");
    try {
        (void)open(missing);
        FAIL() << "opened a missing file";
    } catch (const FileNotFoundError& error) {
        EXPECT_EQ(std::string(error.what()), "[Errno 2] No such file or directory: '" + missing + "'");
    }
    EXPECT_THROW((void)open(missing), OSError);
    EXPECT_THROW((void)open(dir_.string()), IsADirectoryError);

    const auto file = path("exists.txt");
    spit(file, "x");
    EXPECT_THROW((void)open(file, "x"), FileExistsError);
    ::chmod(file.c_str(), 0);
    if (::geteuid() != 0) EXPECT_THROW((void)open(file), PermissionError);
    ::chmod(file.c_str(), 0644);
}

TEST_F(IoTest, ModesAreCheckedAsInPython) {
    const auto file = path("m.txt");
    spit(file, "x");
    auto message = [&](auto&& fn) {
        try {
            fn();
        } catch (const ValueError& error) {
            return std::string(error.what());
        }
        return std::string("no error");
    };
    EXPECT_EQ(message([&] { (void)open(file, "rz"); }), "invalid mode: 'rz'");
    EXPECT_EQ(message([&] { (void)open(file, "rr"); }), "invalid mode: 'rr'");
    EXPECT_EQ(message([&] { (void)open(file, "rw"); }), "must have exactly one of create/read/write/append mode");
    EXPECT_EQ(message([&] { (void)open<Bytes>(file, "rbt"); }), "can't have text and binary mode at once");
    EXPECT_EQ(message([&] { (void)open(file, "r", 0); }), "can't have unbuffered text I/O");
    EXPECT_EQ(message([&] { (void)open(file, "r", -1, "utf-8", "strict", std::string_view("x")); }),
        "illegal newline value: x");
    EXPECT_THROW((void)open(file, "rb"), ValueError);       // binary needs open<Bytes>
    EXPECT_THROW((void)open<Bytes>(file, "rt"), ValueError);  // and text open<str>
    EXPECT_THROW((void)open(file, "r", -1, "utf-16"), LookupError);
}

TEST_F(IoTest, WrongDirectionAndClosedFiles) {
    const auto file = path("d.txt");
    auto w = open(file, "w");
    EXPECT_THROW(w.read(), io::UnsupportedOperation);
    w.close();
    w.close();  // closing twice is fine
    EXPECT_TRUE(w.closed());
    try {
        w.write(str("x"));
        FAIL() << "wrote to a closed file";
    } catch (const ValueError& error) {
        EXPECT_EQ(std::string(error.what()), "I/O operation on closed file.");
    }
    auto r = open(file);
    EXPECT_THROW(r.write(str("x")), io::UnsupportedOperation);
    EXPECT_FALSE(r.writable());
    EXPECT_TRUE(r.readable());
}

TEST_F(IoTest, AppendAndUpdateModes) {
    const auto file = path("u.txt");
    spit(file, "abc\n");
    {
        auto a = open(file, "a");
        EXPECT_EQ(a.tell(), 4);
        a.write(str("def\n"));
    }
    EXPECT_EQ(slurp(file), "abc\ndef\n");

    auto f = open(file, "r+");
    EXPECT_EQ(f.readline().utf8(), "abc\n");  // reads ahead, then writing goes where reading stopped
    f.write(str("DEF"));
    f.seek(0);
    EXPECT_EQ(f.read().utf8(), "abc\nDEF\n");
    EXPECT_EQ(f.truncate(4), 4);
    f.close();
    EXPECT_EQ(slurp(file), "abc\n");
}

TEST_F(IoTest, TellAndSeekInText) {
    const auto file = path("t.txt");
    spit(file, "éa\r\nb\n");
    auto f = open(file, "r", 3);
    EXPECT_EQ(f.readline().utf8(), "éa\n");
    const auto at = f.tell();
    EXPECT_EQ(at, 5);  // a byte offset: "é" is two bytes and "\r\n" two
    EXPECT_EQ(f.readline().utf8(), "b\n");
    f.seek(at);
    EXPECT_EQ(f.readline().utf8(), "b\n");
    EXPECT_EQ(f.seek(0, 2), 7);
    EXPECT_THROW(f.seek(1, 1), io::UnsupportedOperation);
    EXPECT_THROW(f.seek(-1), ValueError);
}

TEST_F(IoTest, TellCountsTheFileBytesOfDecodedText) {
    // latin-1 doubles "é" when decoding, and "ignore" drops the bad byte: tell() is still the
    // offset in the file.
    const auto file = path("enc.txt");
    spit(file, "\xe9\xe9\n\xff" "b\n");
    auto latin = open(file, "r", -1, "latin-1");
    latin.readline();
    EXPECT_EQ(latin.tell(), 3);
    auto ignoring = open(file, "r", -1, "utf-8", "ignore");
    EXPECT_EQ(ignoring.readline().utf8(), "\n");
    EXPECT_EQ(ignoring.tell(), 3);
    EXPECT_EQ(ignoring.readline().utf8(), "b\n");
    EXPECT_EQ(ignoring.tell(), 6);
}

TEST_F(IoTest, WritingEncodesAndTranslatesNewlines) {
    const auto file = path("w.txt");
    {
        auto f = open(file, "w", -1, "latin-1", "strict", std::string_view("\r\n"));
        f.write(str("café\nend\n"));
    }
    EXPECT_EQ(slurp(file), "caf\xe9\r\nend\r\n");
    auto ascii = open(file, "w", -1, "ascii");
    EXPECT_THROW(ascii.write(str("é")), UnicodeEncodeError);
    auto replacing = open(path("r.txt"), "w", -1, "ascii", "replace");
    replacing.write(str("é!"));
    replacing.close();
    EXPECT_EQ(slurp(path("r.txt")), "?!");
}

TEST_F(IoTest, BinaryFiles) {
    const auto file = path("b.bin");
    {
        auto f = open<Bytes>(file, "wb");
        EXPECT_EQ(f.write(Bytes(std::string("ab\ncd\n\xff", 7))), 7u);
        f.write(ByteArray(std::string("z")));
    }
    auto f = open<Bytes>(file);
    EXPECT_EQ(f.read(2), Bytes(std::string("ab")));
    EXPECT_EQ(f.readline(), Bytes(std::string("\n")));
    EXPECT_EQ(f.tell(), 3);
    std::vector<Bytes> rest;
    for (Bytes& line : f) rest.push_back(line);
    ASSERT_EQ(rest.size(), 2u);
    EXPECT_EQ(rest[1], Bytes(std::string("\xffz", 2)));
    f.seek(-2, 2);
    EXPECT_EQ(f.read(), Bytes(std::string("\xffz", 2)));
    EXPECT_EQ(f.read(5), Bytes());
    EXPECT_EQ(f.mode().utf8(), "rb");
    EXPECT_EQ(f.__repr__().utf8(), "<_io.BufferedReader name='" + file + "'>");
}

TEST_F(IoTest, PathsAndDescriptors) {
    const fs::path file = dir_ / "p.txt";
    {
        auto f = open(file, "w");  // a std::filesystem::path
        f.write(str("via path"));
    }
    EXPECT_EQ(open(str(file.string())).read().utf8(), "via path");
    auto f = open(file);
    EXPECT_EQ(f.__repr__().utf8(), "<_io.TextIOWrapper name='" + file.string() + "' mode='r' encoding='utf-8'>");

    const int fd = ::dup(f.fileno());
    {
        auto g = open(fd, "r", -1, "utf-8", "strict", std::nullopt, false);  // closefd=False
        EXPECT_EQ(g.name().utf8(), std::to_string(fd));
    }
    EXPECT_NE(::fcntl(fd, F_GETFD), -1);  // still open
    ::close(fd);
}

TEST_F(IoTest, PrintFormatsLikePython) {
    const auto file = path("print.txt");
    {
        auto f = open(file, "w");
        print(str("a"), 1, 2.5, true, nullptr, Int(7), List{1, "x"}, kw::file = f);
        print("x", "y", kw::sep = ", ", kw::end = "!\n", kw::file = f, kw::flush = true);
        print(kw::file = f);
        print(1e16, 0.1, kw::sep = "|", kw::file = f);
    }
    // (pyish's repr quotes strings with double quotes.)
    EXPECT_EQ(slurp(file), "a 1 2.5 True None 7 [1, \"x\"]\nx, y!\n\n1e+16|0.1\n");
}

// Runs fn with fd target (0 or 1) redirected to file.
template<typename Fn>
void redirected(int target, const std::string& file, int flags, Fn&& fn) {
    std::fflush(nullptr);
    const int saved = ::dup(target);
    const int fd = ::open(file.c_str(), flags, 0644);
    ::dup2(fd, target);
    ::close(fd);
    fn();
    ::dup2(saved, target);
    ::close(saved);
}

TEST_F(IoTest, StandardStreamsPrintAndInput) {
    const auto out = path("stdout.txt");
    redirected(1, out, O_WRONLY | O_CREAT | O_TRUNC, [] {
        print("to", "stdout");
        sys::stdout_().flush();
    });
    EXPECT_EQ(slurp(out), "to stdout\n");
    EXPECT_EQ(sys::stdout_().name().utf8(), "<stdout>");
    EXPECT_EQ(sys::stderr_().errors().utf8(), "backslashreplace");

    const auto in = path("stdin.txt");
    spit(in, "first line\nsecond");
    redirected(0, in, O_RDONLY, [] {
        EXPECT_EQ(input().utf8(), "first line");
        EXPECT_EQ(input().utf8(), "second");
        EXPECT_THROW(input(), EOFError);
    });
}

} // namespace
} // namespace pyish
