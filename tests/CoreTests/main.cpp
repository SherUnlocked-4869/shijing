#include "test_harness.h"

#include <cstdio>
#include <string_view>

void runViewportTests(testing::Context& ctx);
void runNavigationTests(testing::Context& ctx);
void runPresentGateTests(testing::Context& ctx);

namespace {

using SuiteFn = void (*)(testing::Context&);

struct Suite {
    const char* name;
    SuiteFn run;
};

} // namespace

int main(int argc, char** argv) {
    const std::string_view filter = argc > 1 ? std::string_view(argv[1]) : std::string_view();
    const Suite suites[] = {
        {"viewport", &runViewportTests},
        {"navigation", &runNavigationTests},
        {"present_gate", &runPresentGateTests},
    };

    int totalChecks = 0;
    int totalFailures = 0;
    int ran = 0;
    for (const Suite& suite : suites) {
        if (!filter.empty() && filter != suite.name) {
            continue;
        }
        testing::Context ctx;
        std::printf("== suite %s ==\n", suite.name);
        suite.run(ctx);
        std::printf("-- suite %s: %d checks, %d failures\n", suite.name, ctx.checks, ctx.failures);
        totalChecks += ctx.checks;
        totalFailures += ctx.failures;
        ++ran;
    }
    if (ran == 0) {
        std::printf("no suite matched '%s'\n", argc > 1 ? argv[1] : "");
        return 2;
    }
    std::printf("TOTAL: %d checks, %d failures\n", totalChecks, totalFailures);
    return totalFailures == 0 ? 0 : 1;
}
