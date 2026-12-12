#include "../uninstall.h"
#include "../../common/windows/windows.h"
#include "../../common/windows/registry.h"

#include <Windows.h>
#include <objbase.h>

#pragma comment(lib, "Advapi32.lib")
#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "User32.lib")

void Installer::Platform::ShowUninstallResult(const WString & caption, const WString & message, bool success)
{
	MessageBoxW(nullptr, message.GetData(), caption.GetData(),
		MB_OK | MB_SETFOREGROUND | (success ? MB_ICONINFORMATION : MB_ICONERROR));
}

Reflex::UInt32 Installer::Platform::RemoveFile(const WString & path)
{
	if (DeleteFileW(path.GetData())) return ERROR_SUCCESS;
	auto error = GetLastError();
	return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? ERROR_SUCCESS : error;
}

Reflex::UInt32 Installer::Platform::CheckUninstallRegistration(const WString & exe, WString::View id)
{
	auto key = Join(Windows::kUninstallRoot, id);
	auto expected = Windows::UninstallCommand(exe);
	Array<WChar> registered(expected.GetSize() + 1);
	DWORD bytes = DWORD(registered.GetSize() * sizeof(WChar));
	auto error = RegGetValueW(HKEY_LOCAL_MACHINE, key.GetData(), L"UninstallString",
		RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, registered.GetData(), &bytes);
	if (error) return error;
	if (bytes != (expected.GetSize() + 1) * sizeof(WChar) || WString::View(registered.GetData(), expected.GetSize()) != expected) return kInvalidData;
	return ERROR_SUCCESS;
}

Reflex::UInt32 Installer::Platform::UnregisterUninstall(const WString & exe, const WString & folder, WString::View id, WString & problem)
{
	problem = exe;
	GUID cleanup_id;
	auto hr = CoCreateGuid(&cleanup_id);
	if (FAILED(hr)) return HRESULT_FACILITY(hr) == FACILITY_WIN32 ? HRESULT_CODE(hr) : UInt32(hr);
	wchar_t suffix[39];
	StringFromGUID2(cleanup_id, suffix, GetArraySize(suffix));

	auto original = Replace(exe, L'/', L'\\');
	auto cleanup = Replace(Join(folder, L"Uninstall-", WString::View(suffix, GetArraySize(suffix) - 1), L".tmp"), L'/', L'\\');
	// The next install can reuse Uninstall.exe before Windows processes the reboot queue.
	if (!MoveFileExW(original.GetData(), cleanup.GetData(), 0)) return GetLastError();

	UInt32 error = ERROR_SUCCESS;
	if (!MoveFileExW(cleanup.GetData(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT)) error = GetLastError();
	else if (!MoveFileExW(Replace(folder, L'/', L'\\').GetData(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT)) error = GetLastError();
	else
	{
		problem = L"Windows Installed Apps registration";
		auto key = Join(Windows::kUninstallRoot, id);
		error = RegDeleteKeyExW(HKEY_LOCAL_MACHINE, key.GetData(), KEY_WOW64_64KEY, 0);
		if (error == ERROR_FILE_NOT_FOUND) error = ERROR_SUCCESS;
	}
	if (error) MoveFileExW(cleanup.GetData(), original.GetData(), 0);
	return error;
}
