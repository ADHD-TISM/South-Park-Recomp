// Checks of core.hpp without a window. Run by launcher/build.sh's caller: ./launcher_test
#include "core.hpp"

#define CHECK(x) do { count++; if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); failed++; } } while (0)

int main() {
    using namespace core;
    int count = 0, failed = 0;

    const std::string ini = "# note volume = 5\r\nVolume = 100 # loud\r\nmsaa=2\r\n";
    CHECK(parse_ini(ini).at("volume") == "100" && parse_ini(ini).size() == 2);
    CHECK(edit_ini(ini, { { "volume", "40" } }) == "# note volume = 5\r\nvolume = 40\r\nmsaa=2\r\n");
    CHECK(edit_ini("a = 1", { { "b", "2" } }) == "a = 1\nb = 2\n");
    CHECK(edit_ini("", { { "b", "2" } }) == "b = 2\n");

    const json acts = json::parse(R"([{"key":"fire"},{"key":"jump"},{"key":"next"}])");
    const auto equal = [](const std::string& a, const std::string& b) { return a == b; };
    const Values held{ { "fire", "r2, l2" }, { "jump", "a" }, { "next", "r1, y" } };
    CHECK((rebind(acts, held, "fire", "a", equal) == Values{ { "fire", "a" }, { "jump", "r2, l2" } }));   // jump is not left without
    CHECK((rebind(acts, held, "fire", "y", equal) == Values{ { "fire", "y" }, { "next", "r1" } }));
    CHECK((rebind(acts, held, "next", "y", equal) == Values{ { "next", "y" } }));
    CHECK((rebind(acts, { { "fire", "" }, { "jump", "a" } }, "fire", "a", equal) == Values{ { "fire", "a" }, { "jump", "" } }));

    CHECK(version_parts("v0.3.7") > version_parts("0.3.6"));
    CHECK(version_parts("v0.3.6") > version_parts("0.3.6-test4"));
    CHECK(version_parts("v0.10.0") > version_parts("v0.9.9"));
    CHECK(version_parts("v0.3.7") > version_parts(""));

    CHECK(desktop_exec("/a b/x") == "\"/a b/x\"");
    CHECK(desktop_exec("/50%/$x\"") == "\"/50%%/\\\\$x\\\\\"\"");
    CHECK(url_encode("/a b/\xC3\xA9") == "%2Fa%20b%2F%C3%A9");

    const char* asset = R"({"tag_name":"v1.2.3","assets":[{"name":"X-source.zip","digest":"sha256:00","size":1,"browser_download_url":"u"},
        {"name":"X-v1.2.3-Linux-x86_64.tar.xz","digest":"sha256:ab","size":7,"browser_download_url":"https://e/x"}]})";
    CHECK(read_release(asset).sha256 == "ab" && read_release(asset).size == 7 && read_release(asset).url == "https://e/x");
    CHECK(read_release(R"({"tag_name":"v1","assets":[]})").name.empty());
    bool refused = false;
    try { read_release(R"({"tag_name":"v1","assets":[{"name":"X-Linux-x86_64.tar.xz","digest":null,"size":1,"browser_download_url":"u"}]})"); }
    catch (const std::exception&) { refused = true; }
    CHECK(refused);

    CHECK(run({ "sh", "-c", "echo \"$HI\"; exit 3" }, true, { { "HI", "yo" } }).code == 3);
    CHECK(run({ "sh", "-c", "echo \"$HI\"" }, true, { { "HI", "yo" } }).output == "yo\n");
    CHECK(run({ "/nothing/here" }).code == 127);
    CHECK(run({ "sh", "-c", "kill -9 $$" }).code == 137);

    printf("%d checks, %d failed\n", count, failed);
    return failed != 0;
}
