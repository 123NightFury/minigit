// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：暂存区索引的单元测试（JSON 契约、排序、落盘往返、非法输入）
// 人工修改：待补充
// ==========================================

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

#include "Exceptions.hpp"
#include "Repository.hpp"
#include "TempDir.hpp"

using minigit::FileStatus;
using minigit::Stage;
using minigit::StageEntry;
using minigit::statusFromString;
using minigit::toString;

namespace {

/// 索引文件的 JSON 长这样（字段名就是契约，改名字必须两边一起改）：
/// { "version": 1, "entries": [ { "path": "a.txt", "hash": "…", "status": "staged" } ] }
nlohmann::json sampleIndex() {
    return nlohmann::json{
        {"version", 1},
        {"entries", nlohmann::json::array({
                        {{"path", "src/main.cpp"}, {"hash", "1111"}, {"status", "staged"}},
                        {{"path", "a.txt"}, {"hash", "2222"}, {"status", "modified"}},
                    })},
    };
}

}  // namespace

TEST_CASE("状态枚举与 JSON 字符串双向映射", "[stage]") {
    REQUIRE(toString(FileStatus::Untracked) == "untracked");
    REQUIRE(toString(FileStatus::Staged) == "staged");
    REQUIRE(toString(FileStatus::Modified) == "modified");
    REQUIRE(toString(FileStatus::Deleted) == "deleted");
    REQUIRE(toString(FileStatus::Unmodified) == "unmodified");

    REQUIRE(statusFromString("staged") == FileStatus::Staged);
    REQUIRE(statusFromString("untracked") == FileStatus::Untracked);

    // 契约：非法字符串必须抛 ParseError，而不是静默返回默认值
    REQUIRE_THROWS_AS(statusFromString("whatever"), minigit::ParseError);
}

TEST_CASE("索引反序列化后按路径升序排列", "[stage]") {
    const Stage stage = Stage::fromJson(sampleIndex(), std::filesystem::path("index.json"));

    REQUIRE(stage.entries().size() == 2);
    REQUIRE(stage.entries()[0].path == "a.txt");
    REQUIRE(stage.entries()[1].path == "src/main.cpp");
    REQUIRE(stage.contains("a.txt"));
    REQUIRE_FALSE(stage.contains("不存在.txt"));

    const auto found = stage.find("src/main.cpp");
    REQUIRE(found.has_value());
    REQUIRE(found->hash == "1111");
    REQUIRE(found->status == FileStatus::Staged);
}

TEST_CASE("索引 JSON 往返不丢字段", "[stage]") {
    const Stage first = Stage::fromJson(sampleIndex(), std::filesystem::path("index.json"));
    const nlohmann::json dumped = first.toJson();

    REQUIRE(dumped.at("version").get<int>() == Stage::kIndexVersion);
    REQUIRE(dumped.at("entries").size() == 2);
    REQUIRE(dumped.at("entries")[0].at("status").get<std::string>() == "modified");

    const Stage second = Stage::fromJson(dumped, std::filesystem::path("index.json"));
    REQUIRE(second.entries() == first.entries());
}

TEST_CASE("索引可以落盘并重新读回", "[stage]") {
    minigit_test::TempDir temp;
    const auto index_file = temp.path() / ".minigit" / "index.json";

    Stage stage = Stage::fromJson(sampleIndex(), index_file);
    stage.save();
    REQUIRE(std::filesystem::exists(index_file));

    Stage reloaded(index_file);
    reloaded.load();
    REQUIRE(reloaded.entries().size() == 2);
    REQUIRE(reloaded.entries()[1].path == "src/main.cpp");
}

TEST_CASE("索引文件不存在时视为空索引", "[stage]") {
    minigit_test::TempDir temp;
    Stage stage(temp.path() / ".minigit" / "index.json");

    REQUIRE_NOTHROW(stage.load());
    REQUIRE(stage.entries().empty());
}

TEST_CASE("非法索引内容抛 ParseError", "[stage][error]") {
    SECTION("版本号不支持") {
        auto bad = sampleIndex();
        bad["version"] = 999;
        REQUIRE_THROWS_AS(Stage::fromJson(bad, "index.json"), minigit::ParseError);
    }
    SECTION("缺少 entries 字段") {
        nlohmann::json bad{{"version", 1}};
        REQUIRE_THROWS_AS(Stage::fromJson(bad, "index.json"), minigit::ParseError);
    }
    SECTION("entries 不是数组") {
        nlohmann::json bad{{"version", 1}, {"entries", "oops"}};
        REQUIRE_THROWS_AS(Stage::fromJson(bad, "index.json"), minigit::ParseError);
    }
}
