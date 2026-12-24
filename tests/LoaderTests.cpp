#include "Session.h"
#include <cstdio>

// Override only this test process's runtime manifest. Never modify the registry.
int main() {
    auto file = std::filesystem::absolute("missing-test-runtime.json");
    if (std::filesystem::exists(file) || !SetEnvironmentVariableW(L"XR_RUNTIME_JSON", file.c_str())) return 1;
    vr::Session session;
    for (int i = 0; i < 2; ++i) {
        session.start({}, {});
        session.join();
        auto status = session.status();
        std::printf("Missing runtime attempt %d: %s\n", i + 1, status.message.c_str());
        if (!status.error || session.active() || session.capturing() ||
            status.end != vr::SessionEnd::NoRuntime ||
            status.message.find("No active OpenXR runtime") == std::string::npos) return 1;
    }
    return 0;
}
