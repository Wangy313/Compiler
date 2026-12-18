// g++ -std=c++17 -Isrc tests/pass_manager.cpp -o /tmp/pass-manager-test
#include "optimization/pass_manager.hpp"

#include <cassert>
#include <sstream>

int main() {
    using Manager = optimization::PassManager<std::string>;
    Manager passes([](const std::string& s) { return s.size(); });
    std::string unit;
    assert(!passes.Run(unit));

    passes.Add("append", [](std::string& s) {
        s += 'a';
        return true;
    });
    passes.Add("disabled", [](std::string& s) {
        s.clear();
        return true;
    }, false);
    passes.Add("replace", [](std::string& s) {
        assert(s == "a");
        s[0] = 'b';
        return true;
    });
    passes.Add("noop", [](std::string&) { return false; });

    std::ostringstream log;
    bool changed = passes.Run(unit, &log, "test");
    assert(changed && unit == "b");
    assert(log.str() == "[Pass] test append changed 0 -> 1\n"
                        "[Pass] test disabled skipped\n"
                        "[Pass] test replace changed 1 -> 1\n"
                        "[Pass] test noop unchanged 1 -> 1\n");

    // 不输出日志时跳过统计，不影响 Pass 的执行。
    Manager silent([](const std::string& s) {
        assert(false);
        return s.size();
    });
    silent.Add("noop", [](std::string&) { return false; });
    assert(!silent.Run(unit));
}
