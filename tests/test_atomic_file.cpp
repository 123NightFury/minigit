#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "AtomicFile.hpp"
#include "Exceptions.hpp"
#include "TempDir.hpp"

using minigit::AtomicFile;
using minigit::PathError;
namespace fs = std::filesystem;

namespace {

    std::string slurp(const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    bool tempLeftBehind(const fs::path& target) {
        return fs::exists(target.string() + ".tmp");
    }

    bool runningAsRoot() {
#ifndef _WIN32
        return geteuid() == 0;
#else
        return false;
#endif
    }

}  // namespace

TEST_CASE("write + commit：内容就位且临时文件被清掉", "[atomic][ok]") {
    const minigit_test::TempDir tmp("mg-af-basic");
    const fs::path target = tmp.path() / "index.json";

    {
        AtomicFile af(target);
        CHECK(af.target() == target);
        CHECK(af.tempPath().string().find(".tmp") != std::string::npos);
        REQUIRE(fs::exists(af.tempPath()));   // 构造即建好临时文件
        af.write("{\"head\":\"abc123\"}");
        af.commit();
    }

    CHECK(slurp(target) == "{\"head\":\"abc123\"}");
    CHECK_FALSE(tempLeftBehind(target));
}

TEST_CASE("未 commit 就析构：目标文件保持原样，临时文件被自动删除", "[atomic][raii]") {
    const minigit_test::TempDir tmp("mg-af-raii");
    const fs::path target = tmp.path() / "HEAD";

    {
        AtomicFile af(target);
        af.write("半个 JSON {\"broken\": ");
    }

    CHECK_FALSE(fs::exists(target));
    CHECK_FALSE(tempLeftBehind(target));
}

TEST_CASE("已存在的内容：commit 失败时旧文件必须完好", "[atomic][rollback]") {
    const minigit_test::TempDir tmp("mg-af-overwrite");
    const fs::path target = tmp.path() / "config.json";
    {
        std::ofstream out(target, std::ios::binary);
        out << "OLD";
    }

    {
        AtomicFile af(target);
        af.write("NEW");
        // 析构时未 commit
    }
    CHECK(slurp(target) == "OLD");

    {
        AtomicFile af(target);
        af.write("NEW");
        af.commit();
    }
    CHECK(slurp(target) == "NEW");
    CHECK_FALSE(tempLeftBehind(target));
}

TEST_CASE("stream() 与 write() 混用：两种出口都落进同一临时文件", "[atomic][stream]") {
    const minigit_test::TempDir tmp("mg-af-stream");
    const fs::path target = tmp.path() / "mixed.txt";

    {
        AtomicFile af(target);
        af.stream() << "line1\n";
        af.write("line2\n");
        af.stream() << "line3\n";
        af.commit();
    }
    CHECK(slurp(target) == "line1\nline2\nline3\n");
}

TEST_CASE("中文与二进制字节按原样写出（UTF-8 无转码、无截断）", "[atomic][utf8]") {
    const minigit_test::TempDir tmp("mg-af-utf8");
    const fs::path target = tmp.path() / "blob.bin";

    std::string payload;
    payload += "提交说明：第一次提交\n";
    payload.push_back('\0');
    payload += "\xFF\xFE binary tail";
    payload += "作者：A同学";

    {
        AtomicFile af(target);
        af.write(payload);
        af.commit();
    }
    const std::string back = slurp(target);
    CHECK(back.size() == payload.size());
    CHECK(back == payload);
}

TEST_CASE("父目录不存在：构造抛 PathError，不留下任何文件", "[atomic][error]") {
    const minigit_test::TempDir tmp("mg-af-nodir");
    const fs::path target = tmp.path() / "nope" / "deep" / "index.json";

    {
        AtomicFile* probe = nullptr;
        CHECK_THROWS_AS((probe = new AtomicFile(target)), PathError);
        delete probe;
    }
    CHECK_FALSE(fs::exists(target));
    CHECK_FALSE(tempLeftBehind(target));
}

TEST_CASE("目标是目录而不是文件：commit 失败且旧状态不被破坏", "[atomic][error]") {
    const minigit_test::TempDir tmp("mg-af-isdir");
    const fs::path target = tmp.path() / "a_directory";
    fs::create_directories(target);

    {
        AtomicFile af(target);
        af.write("x");
        CHECK_THROWS_AS(af.commit(), PathError);
    }
    CHECK(fs::is_directory(target));
}

TEST_CASE("目录不可写：commit 抛 PathError 且不留下半文件", "[atomic][error][perm]") {
    if (runningAsRoot()) {
        WARN("以 root 运行：chmod 对 root 无约束力，本用例跳过（非 root 的 CI 上会真正执行）");
        return;
    }
#ifndef _WIN32
    const minigit_test::TempDir tmp("mg-af-readonly");
    const fs::path dir = tmp.path() / "ro";
    fs::create_directories(dir);
    fs::permissions(dir, fs::perms::owner_read | fs::perms::owner_exec);

    const fs::path target = dir / "index.json";
    {
        AtomicFile af(target);
        af.write("{}");
        CHECK_THROWS_AS(af.commit(), PathError);
    }
    CHECK_FALSE(fs::exists(target));
    fs::permissions(dir, fs::perms::all);   // 还原，否则 TempDir 析构删不掉
#endif
}

TEST_CASE("同一目标连续原子替换两次：最后一次生效", "[atomic][ok]") {
    const minigit_test::TempDir tmp("mg-af-twice");
    const fs::path target = tmp.path() / "refs_heads_main";

    for (const std::string sha : {"1111111111111111111111111111111111111111",
        "2222222222222222222222222222222222222222"}) {
        AtomicFile af(target);
        af.write(sha + "\n");
        af.commit();
    }
    CHECK(slurp(target) == "2222222222222222222222222222222222222222\n");
    CHECK_FALSE(tempLeftBehind(target));
}

TEST_CASE("空内容也要产出合法的空文件", "[atomic][edge]") {
    const minigit_test::TempDir tmp("mg-af-empty");
    const fs::path target = tmp.path() / "empty.txt";

    {
        AtomicFile af(target);
        af.write("");
        af.commit();
    }
    REQUIRE(fs::exists(target));
    CHECK(slurp(target).empty());
    CHECK_FALSE(tempLeftBehind(target));
}

TEST_CASE("commit 之后再析构：不会把已经就位的目标文件删掉", "[atomic][edge]") {
    const minigit_test::TempDir tmp("mg-af-double");
    const fs::path target = tmp.path() / "final.txt";

    {
        AtomicFile af(target);
        af.write("done");
        af.commit();
        af.commit();
    }
    CHECK(slurp(target) == "done");
}