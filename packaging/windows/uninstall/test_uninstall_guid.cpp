// Packed-GUID round trips against registry keys written by real 7ZLAF Studio MSIs.

#include <cstdio>
#include <string>

#include "zlaf_uninstall_codes.hpp"
#include "zlaf_uninstall_guid.hpp"

using namespace zlaf_uninstall;

namespace {

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

}  // namespace

int main() {
    // HKCU\Software\Microsoft\Installer\UpgradeCodes\<packed> for the shipping MSI UpgradeCode.
    expect(pack_guid(L"{6C9F0F19-76AF-4B10-8AE5-14654E2CB56C}") == L"91F0F9C6FA6701B4A85E4156E4C25BC6", "pack MSI UpgradeCode");
    expect(pack_guid(L"6c9f0f19-76af-4b10-8ae5-14654e2cb56c") == L"91F0F9C6FA6701B4A85E4156E4C25BC6", "pack lower-case without braces");
    expect(unpack_guid(L"91F0F9C6FA6701B4A85E4156E4C25BC6") == L"{6C9F0F19-76AF-4B10-8AE5-14654E2CB56C}", "unpack MSI UpgradeCode");

    // Products\<packed> value name registered by 7ZLAF Studio 0.0.6.1-beta4.
    const auto beta4 = unpack_guid(L"3ADEA68FD65F20044BDF5B45D5ED5BEB");
    expect(beta4.has_value() && pack_guid(*beta4) == L"3ADEA68FD65F20044BDF5B45D5ED5BEB", "beta4 ProductCode round trip");
    expect(beta4 == L"{F86AEDA3-F56D-4002-B4FD-B5545DDEB5BE}", "beta4 ProductCode unpacked");

    expect(!unpack_guid(L"91F0F9C6FA6701B4A85E4156E4C25BC").has_value(), "reject 31 hex digits");
    expect(!unpack_guid(L"91F0F9C6FA6701B4A85E4156E4C25BCZ").has_value(), "reject non-hex");
    expect(canonical_guid(L"a7e4c2b1-9f38-4d6a-b1e0-2c8f5a91d473") == L"{A7E4C2B1-9F38-4D6A-B1E0-2C8F5A91D473}", "canonicalize");
    expect(!canonical_guid(L"{A7E4C2B1-9F38-4D6A-B1E0-2C8F5A91D47}").has_value(), "reject short GUID");

    // Codes generated from the WiX sources must be well-formed.
    expect(canonical_guid(kMsiUpgradeCode) == std::wstring(kMsiUpgradeCode), "generated MSI UpgradeCode is canonical");
    expect(canonical_guid(kBundleUpgradeCode) == std::wstring(kBundleUpgradeCode), "generated bundle UpgradeCode is canonical");
    expect(std::wstring(kMsiUpgradeCode) != std::wstring(kBundleUpgradeCode), "MSI and bundle UpgradeCodes differ");

    if (g_failures == 0) std::puts("test_uninstall_guid: all checks passed");
    return g_failures == 0 ? 0 : 1;
}
