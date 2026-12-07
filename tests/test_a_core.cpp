// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：A 层核心逻辑的自测：原子写、忽略规则、对象库、暂存区、提交、分支、三方合并
// 人工修改：待补充（B 同学可以在此基础上继续加用例）
// ==========================================

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "AtomicFile.hpp"
#include "Exceptions.hpp"
#include "IgnoreRules.hpp"
#include "Logger.hpp"
#include "ObjectStore.hpp"
#include "Repository.hpp"
#include "TempDir.hpp"

using minigit::AtomicFile;
using minigit::FileStatus;
using minigit::IgnoreRules;
using minigit::ObjectStore;
using minigit::Repository;

namespace
{

/// 往文件里写一段文本（测试里用得最多的一句话）。
void writeFile(const std::filesystem::path& file, const std::string& content)
{
    std::filesystem::create_directories(file.parent_path());
    std::ofstream output(file, std::ios::binary | std::ios::trunc);
    output << content;
}

std::string readFile(const std::filesystem::path& file)
{
    std::ifstream input(file, std::ios::binary);
    return std::string{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

/// 让测试输出保持干净（Logger 默认会打印 info）。
struct QuietLog
{
    QuietLog()
    {
        minigit::Logger::setLevel(minigit::LogLevel::Silent);
    }
    ~QuietLog()
    {
        minigit::Logger::setLevel(minigit::LogLevel::Info);
    }
};

} // namespace

// ============================================================================
// 1. AtomicFile
// ============================================================================

TEST_CASE("AtomicFile 写完才生效，且不留临时文件", "[a][atomic]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto target = temp.path() / "a.json";

    writeFile(target, "old");

    {
        AtomicFile file(target);
        file.write("new");
        file.commit();
    }

    REQUIRE(readFile(target) == "new");
    REQUIRE_FALSE(std::filesystem::exists(temp.path() / "a.json.tmp"));
}

TEST_CASE("AtomicFile 没 commit 就析构会自动回滚", "[a][atomic]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto target = temp.path() / "b.json";

    writeFile(target, "old");

    {
        AtomicFile file(target);
        file.write("half written");
        // 故意不调用 commit() —— 模拟中途抛异常/提前 return
    }

    REQUIRE(readFile(target) == "old");                                 // 原文件没被破坏
    REQUIRE_FALSE(std::filesystem::exists(temp.path() / "b.json.tmp")); // 临时文件被清理
}

// ============================================================================
// 2. IgnoreRules
// ============================================================================

TEST_CASE("忽略规则支持目录、通配符、锚定与取反", "[a][ignore]")
{
    IgnoreRules rules = IgnoreRules::builtin();
    rules.addPattern("*.log");
    rules.addPattern("/dist");
    rules.addPattern("node_modules/");
    rules.addPattern("!keep.log");

    REQUIRE(rules.ignored(".minigit/index.json", false));
    REQUIRE(rules.ignored("build/app.exe", false));
    REQUIRE(rules.ignored("src/debug.log", false));
    REQUIRE(rules.ignored("dist/bundle.js", false));
    REQUIRE(rules.ignored("src/node_modules/a/b.js", false));
    REQUIRE(rules.ignored("node_modules", true));

    REQUIRE_FALSE(rules.ignored("keep.log", false));      // ! 取反优先生效
    REQUIRE_FALSE(rules.ignored("src/dist/bundle.js", false)); // /dist 只锚定仓库根
    REQUIRE_FALSE(rules.ignored("src/main.cpp", false));
}

// ============================================================================
// 3. ObjectStore
// ============================================================================

TEST_CASE("相同内容只占一份对象，哈希落在两级目录", "[a][object]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;

    ObjectStore store(temp.path() / "objects");
    const std::string first = store.storeBytes("hello minigit");
    const std::string second = store.storeBytes("hello minigit");

    REQUIRE(first == second);
    REQUIRE(first.size() == 40);
    REQUIRE(store.exists(first));
    REQUIRE(store.count() == 1); // 内容寻址 = 自动去重

    const auto path = store.pathFor(first);
    REQUIRE(path.parent_path().filename().string() == first.substr(0, 2));
    REQUIRE(path.filename().string() == first.substr(2));
}

TEST_CASE("二进制内容（非 UTF-8）也能存进去并原样还原", "[a][object]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;

    ObjectStore store(temp.path() / "objects");
    std::string binary;
    binary.push_back('\x00');
    binary.push_back('\xFF');
    binary.push_back('\x80');
    binary.push_back('A');

    const std::string hash = store.storeBytes(binary);
    REQUIRE(store.readBlobBytes(hash) == binary);

    const auto target = temp.path() / "restored.bin";
    store.restoreBlob(hash, target);
    REQUIRE(readFile(target) == binary);

    // 非法哈希必须报错，而不是悄悄返回空
    REQUIRE_THROWS_AS(store.load("not-a-hash"), minigit::ObjectNotFoundError);
}

// ============================================================================
// 4. Stage
// ============================================================================

TEST_CASE("add 会算出内容哈希并按路径排序", "[a][stage]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto root = temp.path();

    writeFile(root / "src" / "b.cpp", "int b;");
    writeFile(root / "a.txt", "hello");

    minigit::Stage stage(root / ".minigit" / "index.json");
    stage.add(root, root / "src" / "b.cpp");
    stage.add(root, "a.txt");

    REQUIRE(stage.entries().size() == 2);
    REQUIRE(stage.entries()[0].path == "a.txt");     // 排序：a 在前
    REQUIRE(stage.entries()[1].path == "src/b.cpp");
    REQUIRE(stage.entries()[0].hash == minigit::sha1Hex("hello"));
}

TEST_CASE("add 拒绝不存在的文件和仓库内部文件", "[a][stage][error]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto root = temp.path();

    minigit::Stage stage(root / ".minigit" / "index.json");

    REQUIRE_THROWS_AS(stage.add(root, "nope.txt"), minigit::PathError);

    writeFile(root / ".minigit" / "secret.json", "{}");
    REQUIRE_THROWS_AS(stage.add(root, ".minigit/secret.json"), minigit::PathError);
}

// ============================================================================
// 5. 全链路：add -> status -> commit
// ============================================================================

TEST_CASE("完整链路：未跟踪 -> 已暂存 -> 提交后干净", "[a][flow]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto root = temp.path();

    Repository repo(root);
    repo.init();

    writeFile(root / "a.txt", "hello");

    auto status = repo.status();
    REQUIRE(status.size() == 1);
    REQUIRE(status[0].status == FileStatus::Untracked);

    repo.add("a.txt");
    status = repo.status();
    REQUIRE(status.size() == 1);
    REQUIRE(status[0].status == FileStatus::Staged);

    repo.commit("first commit", "A同学");

    REQUIRE(repo.status().empty());            // 提交后工作区干净
    REQUIRE(repo.headCommitId().size() == 40); // 分支指向一个真实的提交 id
    REQUIRE(repo.log().size() == 1);
    REQUIRE(repo.log()[0].message == "first commit");
    REQUIRE(repo.log()[0].author == "A同学");
    REQUIRE(repo.log()[0].isRoot());
}

TEST_CASE("改动与删除会被 status 识别", "[a][flow]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto root = temp.path();

    Repository repo(root);
    repo.init();
    writeFile(root / "a.txt", "v1");
    writeFile(root / "b.txt", "keep");
    repo.addAll();
    repo.commit("base");

    // 改内容
    writeFile(root / "a.txt", "v2");
    auto status = repo.status();
    REQUIRE(status.size() == 1);
    REQUIRE(status[0].path == "a.txt");
    REQUIRE(status[0].status == FileStatus::Modified);

    // 删文件
    std::filesystem::remove(root / "b.txt");
    status = repo.status();
    REQUIRE(status.size() == 2);
    bool saw_deleted = false;
    for (const auto& entry : status) {
        if (entry.path == "b.txt" && entry.status == FileStatus::Deleted) {
            saw_deleted = true;
        }
    }
    REQUIRE(saw_deleted);
}

TEST_CASE("addAll 会跳过 build 与 .minigit", "[a][flow]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto root = temp.path();

    Repository repo(root);
    repo.init();

    writeFile(root / "src" / "main.cpp", "int main(){}");
    writeFile(root / "build" / "main.o", "object code");
    writeFile(root / ".minigit" / "junk.txt", "x");

    repo.addAll();
    for (const auto& entry : repo.stage().entries())
    {
        REQUIRE(entry.path.rfind("build/", 0) != 0);
        REQUIRE(entry.path.rfind(".minigit/", 0) != 0);
    }
    REQUIRE(repo.stage().entries().size() == 1);
}

// ============================================================================
// 6. 提交链与 log
// ============================================================================

TEST_CASE("多次提交形成父子链，log 从新到旧", "[a][commit]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto root = temp.path();

    Repository repo(root);
    repo.init();

    writeFile(root / "a.txt", "1");
    repo.add("a.txt");
    repo.commit("c1");

    writeFile(root / "a.txt", "2");
    repo.add("a.txt");
    repo.commit("c2");

    const auto commits = repo.log();
    REQUIRE(commits.size() == 2);
    REQUIRE(commits[0].message == "c2");   // 新的在前
    REQUIRE(commits[1].message == "c1");
    REQUIRE(commits[0].parent == commits[1].id); // 链起来了

    // limit 生效
    REQUIRE(repo.log(1).size() == 1);
}

TEST_CASE("空暂存区提交会被拒绝", "[a][commit][error]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;

    Repository repo(temp.path());
    repo.init();

    REQUIRE_THROWS_AS(repo.commit("nothing", "A"), minigit::RepositoryError);
    REQUIRE_THROWS_AS(repo.commit("", "A"), minigit::UsageError);
}

// ============================================================================
// 7. 分支与切换
// ============================================================================

TEST_CASE("切换分支会把工作区还原成该分支的内容", "[a][branch]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto root = temp.path();

    Repository repo(root);
    repo.init();

    writeFile(root / "a.txt", "main-version");
    repo.addAll();
    repo.commit("on main");

    repo.createBranch("dev");
    REQUIRE(repo.listBranches().size() == 2);

    repo.checkout("dev");
    REQUIRE(repo.currentBranch() == "dev");

    writeFile(root / "only-dev.txt", "dev only");
    repo.addAll();
    repo.commit("on dev");

    REQUIRE(std::filesystem::exists(root / "only-dev.txt"));

    repo.checkout("main");
    REQUIRE(repo.currentBranch() == "main");
    REQUIRE_FALSE(std::filesystem::exists(root / "only-dev.txt")); // dev 独有的文件被收走
    REQUIRE(readFile(root / "a.txt") == "main-version");
}

TEST_CASE("工作区脏的时候拒绝切换分支", "[a][branch][error]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto root = temp.path();

    Repository repo(root);
    repo.init();
    writeFile(root / "a.txt", "v1");
    repo.addAll();
    repo.commit("base");

    repo.createBranch("dev");
    writeFile(root / "a.txt", "changed but not committed");

    REQUIRE_THROWS_AS(repo.checkout("dev"), minigit::RepositoryError);
    REQUIRE_THROWS_AS(repo.checkout("不存在"), minigit::RepositoryError);
    REQUIRE_THROWS_AS(repo.createBranch("dev"), minigit::RepositoryError); // 重名
    REQUIRE_THROWS_AS(repo.createBranch("bad name"), minigit::RepositoryError);
}

// ============================================================================
// 8. 合并
// ============================================================================

TEST_CASE("无冲突的三方合并会生成两条父节点的合并提交", "[a][merge]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto root = temp.path();

    Repository repo(root);
    repo.init();

    writeFile(root / "base.txt", "base");
    repo.addAll();
    repo.commit("base");

    // dev 上加一个文件
    repo.createBranch("dev");
    repo.checkout("dev");
    writeFile(root / "dev.txt", "from dev");
    repo.addAll();
    repo.commit("dev work");

    // main 上加另一个文件
    repo.checkout("main");
    writeFile(root / "main.txt", "from main");
    repo.addAll();
    repo.commit("main work");

    repo.merge("dev");

    // 两个分支的成果都在
    REQUIRE(std::filesystem::exists(root / "dev.txt"));
    REQUIRE(std::filesystem::exists(root / "main.txt"));
    REQUIRE(repo.status().empty());

    const auto commits = repo.log();
    REQUIRE(commits.size() == 4); // base + dev work + main work + merge
    bool has_merge = false;
    for (const auto& commit : commits) {
        if (commit.message.find("Merge branch") != std::string::npos) {
            has_merge = true;
            REQUIRE_FALSE(commit.parent.empty());
        }
    }
    REQUIRE(has_merge);
}

TEST_CASE("同一文件被两边改成不同内容时抛合并冲突", "[a][merge][error]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto root = temp.path();

    Repository repo(root);
    repo.init();

    writeFile(root / "conflict.txt", "base");
    repo.addAll();
    repo.commit("base");

    repo.createBranch("dev");
    repo.checkout("dev");
    writeFile(root / "conflict.txt", "dev version");
    repo.addAll();
    repo.commit("dev edit");

    repo.checkout("main");
    writeFile(root / "conflict.txt", "main version");
    repo.addAll();
    repo.commit("main edit");

    REQUIRE_THROWS_AS(repo.merge("dev"), minigit::MergeConflictError);

    // 冲突时不能把工作区搞坏：仍然是 main 的版本
    REQUIRE(readFile(root / "conflict.txt") == "main version");
}

TEST_CASE("已经是祖先的分支合并时什么也不做", "[a][merge]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;
    const auto root = temp.path();

    Repository repo(root);
    repo.init();

    writeFile(root / "a.txt", "1");
    repo.addAll();
    repo.commit("c1");

    repo.createBranch("old");
    writeFile(root / "a.txt", "2");
    repo.addAll();
    repo.commit("c2");

    const auto before = repo.log().size();
    repo.merge("old"); // old 指向 c1，是当前分支的祖先
    REQUIRE(repo.log().size() == before);
}

// ============================================================================
// 9. 未初始化保护
// ============================================================================

TEST_CASE("没 init 就调用业务命令会抛 RepositoryError", "[a][error]")
{
    QuietLog quiet;
    minigit_test::TempDir temp;

    Repository repo(temp.path());
    REQUIRE_THROWS_AS(repo.add("a.txt"), minigit::RepositoryError);
    REQUIRE_THROWS_AS(repo.status(), minigit::RepositoryError);
    REQUIRE_THROWS_AS(repo.commit("x", "A"), minigit::RepositoryError);
    REQUIRE_THROWS_AS(repo.log(), minigit::RepositoryError);

    // 但 readObject 只做哈希校验，非法哈希会抛具体异常
    REQUIRE_THROWS_AS(repo.readObject("zzz"), minigit::ObjectNotFoundError);
}
