// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：仓库初始化、路径规范化、Commit 序列化的单元测试 + 全链路联调用的空测试
// 人工修改：待补充
// ==========================================

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

#include "Commit.hpp"
#include "Exceptions.hpp"
#include "Logger.hpp"
#include "Repository.hpp"
#include "TempDir.hpp"

using minigit::Commit;
using minigit::Repository;

namespace {

Commit makeSampleCommit() {
    Commit commit;
    commit.parent = "";
    commit.branch = "main";
    commit.message = "first commit";
    commit.author = "A";
    commit.timestamp = 1730000000;
    commit.id = minigit::makeCommitId(commit);
    return commit;
}

}  // namespace

// 骨架联调用：只要能跑通就说明 Catch2 + CMake + 编译器链路全通
TEST_CASE("Dummy Test") {
    REQUIRE(true);
}

TEST_CASE("init 会建出完整的仓库骨架", "[repo]") {
    minigit::Logger::setLevel(minigit::LogLevel::Silent);  // 测试输出保持干净

    minigit_test::TempDir temp;
    Repository repo(temp.path());

    REQUIRE_FALSE(repo.isInitialized());
    repo.init();

    REQUIRE(repo.isInitialized());
    REQUIRE(std::filesystem::exists(temp.path() / ".minigit" / "HEAD"));
    REQUIRE(std::filesystem::exists(temp.path() / ".minigit" / "config.json"));
    REQUIRE(std::filesystem::exists(temp.path() / ".minigit" / "index.json"));
    REQUIRE(std::filesystem::is_directory(temp.path() / ".minigit" / "objects"));
    REQUIRE(std::filesystem::is_directory(temp.path() / ".minigit" / "refs" / "heads"));

    // HEAD 存的是分支引用，不是 commit id
    REQUIRE(repo.currentBranch() == "main");

    minigit::Logger::setLevel(minigit::LogLevel::Info);
}

TEST_CASE("重复 init 抛 RepositoryError", "[repo][error]") {
    minigit::Logger::setLevel(minigit::LogLevel::Silent);
    minigit_test::TempDir temp;
    Repository repo(temp.path());
    repo.init();

    REQUIRE_THROWS_AS(repo.init(), minigit::RepositoryError);
    minigit::Logger::setLevel(minigit::LogLevel::Info);
}

TEST_CASE("路径规范化挡住越界路径", "[repo][error]") {
    minigit_test::TempDir temp;
    Repository repo(temp.path());

    REQUIRE(repo.normalizePath("./src/main.cpp") == "src/main.cpp");
    REQUIRE(repo.normalizePath("src/./main.cpp") == "src/main.cpp");
    REQUIRE(repo.normalizePath(temp.path() / "docs" / "a.md") == "docs/a.md");

    // 不能跑到仓库外面去（安全边界，任何命令都必须过这一关）
    REQUIRE_THROWS_AS(repo.normalizePath("../outside.txt"), minigit::PathError);
    REQUIRE_THROWS_AS(repo.normalizePath("."), minigit::PathError);
}

TEST_CASE("Commit 的 JSON 契约字段齐全", "[commit][json]") {
    const Commit commit = makeSampleCommit();

    nlohmann::json json = commit;
    REQUIRE(json.at("id").get<std::string>() == commit.id);
    REQUIRE(json.at("parent").get<std::string>().empty());
    REQUIRE(json.at("branch").get<std::string>() == "main");
    REQUIRE(json.at("message").get<std::string>() == "first commit");
    REQUIRE(json.at("author").get<std::string>() == "A");
    REQUIRE(json.at("timestamp").get<std::int64_t>() == 1730000000);

    const Commit back = json.get<Commit>();
    REQUIRE(back == commit);
    REQUIRE(back.isRoot());
    REQUIRE(back.shortId().size() == 7);
}

TEST_CASE("相同内容生成相同 id，改动任一字段 id 就变", "[commit]") {
    const Commit base = makeSampleCommit();
    REQUIRE(base.id.size() == 40);
    REQUIRE(minigit::makeCommitId(base) == base.id);

    Commit changed = base;
    changed.message = "another message";
    REQUIRE(minigit::makeCommitId(changed) != base.id);
}

TEST_CASE("非法 Commit 会在序列化校验时被拦下", "[commit][error]") {
    Commit commit = makeSampleCommit();

    commit.id = "not-a-hash";
    REQUIRE_THROWS_AS(commit.validate(), minigit::ParseError);

    commit = makeSampleCommit();
    commit.timestamp = 0;
    REQUIRE_THROWS_AS(commit.validate(), minigit::ParseError);

    commit = makeSampleCommit();
    commit.message.clear();
    REQUIRE_THROWS_AS(commit.validate(), minigit::ParseError);
}
