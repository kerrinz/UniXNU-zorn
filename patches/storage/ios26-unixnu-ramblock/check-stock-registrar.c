/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <string.h>
#include "ZornStockRegistrarLine26.h"

int main(void)
{
    assert(zorn_registrar_line("123.992 APP com.apple.calculator registered=0 valid=1 "
        "path=/System/Library/AppPlaceholders/Calculator.app") == 1);
    assert(zorn_registrar_line("124.804 APP com.apple.Preferences registered=1 valid=1 "
        "path=/Applications/Preferences.app") == 0x200);
    assert(zorn_registrar_line("125.000 APP com.apple.weather registered=0 valid=1 path=/private/var/"
        "containers/Bundle/Application/00000000-0000-0000-0000-000000000001/Weather.app") == 0x40);
    assert(zorn_registrar_line("125.000 APP com.apple.weather registered=0 valid=1 path=/var/"
        "containers/Bundle/Application/00000000-0000-0000-0000-00000000000X/Weather.app") == 0x80);
    assert(zorn_registrar_line("125.000 APP com.apple.weather registered=0 valid=0 "
        "path=/Applications/Weather.app") == 0x80);
    assert(zorn_registrar_line("124.848 FINISHED registered=22 expected=256; launches not tested") == 0x1000);
    assert(zorn_coordinator_line("com.apple.weatherkit is distinct") == 0x10000);
    assert(zorn_coordinator_line("_onQueue_setAppRemovabilityForSystemAppPlaceholder: "
               "com.apple.calculator : Error Domain=IXErrorDomain Code=56 ") == 0x1000b);
    assert(zorn_coordinator_line("migrationpluginwrapper com.apple.weather IXCoordinatorIntentAny")
               == 0x13100);
    assert(!zorn_registrar_line(""));
    assert(!zorn_registrar_line("123.000 APP com.apple.weathery registered=1 valid=1 path=/Applications/Weather.app"));
    assert(zorn_installer_line("-[MIFilesystemScanner scan]: Scanned 0 items in container type 1") == 1);
    assert(zorn_installer_line("-[MIFilesystemScanner scan]: Scanned 20 items in container type 1") == 2);
    assert(!zorn_installer_line("-[MIFilesystemScanner scan]: Scanned 0 items in container type 10"));
    assert(zorn_installer_line("-[MISystemAppMigrationState init]: System App Migration is complete.") == 0x10);
}
