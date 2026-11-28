// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include "ZornMigrationCatalog26.h"

using namespace ZornMigrationCatalog26;

int main()
{
    Observations state{};
    constexpr char root[] = "/System/Library/DataClassMigrators";
    auto native = [] { return true; };
    auto other = [] { return false; };
    auto unexpected = [] { assert(false); return false; };
    recordOpen(state, nullptr, unexpected);
    recordOpen(state, "/Applications/Weather.app/Info.plist", unexpected);
    recordOpen(state, "/System/Library/DataClassMigratorsX", unexpected);
    for (auto tail : {"/.migrator/Info.plist", "/CoreLocationMigrator.migrator/Data/Info.plist",
                      "/CoreLocationMigrator.migrator/CoreLocation", "/Unknown.migrator/Info.plist"}) {
        recordOpen(state, (std::string(root) + tail).c_str(), unexpected);
    }
    recordOpen(state, root, other);
    assert(state.services == Directory && !state.manifests && !state.executables);
    recordOpen(state, (std::string(root) + "/").c_str(), native);
    const std::string xpc = "/System/Library/PrivateFrameworks/DataMigration.framework/XPCServices/";
    for (const char *name : {"com.apple.datamigrator", "com.apple.migrationpluginwrapper", "datamigratorhelper"}) {
        recordExec(state, (xpc + name + ".xpc/" + name).c_str());
    }
    assert(state.services == 31);
    std::vector<std::thread> workers;
    for (unsigned i = 0; i < sizeof(plugins) / sizeof(plugins[0]); ++i) {
        workers.emplace_back([&, i] {
            std::string base = std::string(root) + '/' + plugins[i] + ".migrator/";
            recordOpen(state, (base + "Info.plist").c_str(), other);
            base = "/System/Cryptexes/App" + base;
            recordOpen(state, (base + plugins[i]).c_str(), native);
        });
    }
    for (auto &worker : workers) worker.join();
    constexpr uint64_t all = (UINT64_C(1) << 57) - 1;
    assert(state.manifests == all && state.executables == all);
    assert(!state.nativeManifests && state.nativeExecutables == all);
    recordIO(state, UINT64_C(1280) << 20, true, true);
    recordIO(state, UINT64_C(1280) << 20, true, false);
    assert(state.pages == 327680 && state.ioErrors == 2 && state.capacityErrors == 1);
    char line[192];
    const auto bytes = format(state, line, sizeof(line), 31);
    assert(std::string(line, bytes) == "K80 MCAT26 31 1f 01ffffffffffffff 01ffffffffffffff "
                                       "0000000000000000 01ffffffffffffff 327680 2 1\r\n");
    assert(!format(state, line, bytes, 31));
    assert(format(state, line, bytes + 1, 31) == bytes);
}
