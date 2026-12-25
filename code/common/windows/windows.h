#pragma once

#include "../install.h"

namespace Installer::Platform
{
	constexpr WString::View kReceipt = L"files.dat";
	constexpr Int32 kReceiptVersion = 1;
	constexpr UInt32 kMaxSolidBlockSize = 64 * 1024 * 1024;
	constexpr UInt32 kWriteFailed = 0xfffffffe;

	Data::Archive CompressSolid(Data::Archive::View bytes);
	bool DecompressSolid(Data::Archive::View bytes, Data::Archive & output);
	bool ReadReceipt(const WString & filename, Data::PropertySet & receipt);

	UInt64 GetFileVersion(const WString & path);
	constexpr UInt32 kRestartRequired = 3010;		// ERROR_SUCCESS_REBOOT_REQUIRED, returned by scripts
	UInt32 RunPowerShell(const WString & path, ArrayView<WString> environment, WString & problem, WString * output = nullptr);
	Int32 InstallSilently(const Data::PropertySet & args, const Reference<Data::PropertySet> & package);
	bool IsInUse(const WString & path);
	UInt32 RemoveTree(const WString & path);
	void RemoveEmptyFolder(const WString & path);
	void RemoveInnoRegistration(const WString & app_id);
	UInt32 RunScript(void * pipe, const WString & folder, const Data::PropertySet & action, Key32 key, ArrayView<WString> environment, WString & problem);
	void InstallWorker(WString::View channel, const Reference<Data::PropertySet> & package);
	UInt32 UninstallWithElevation(WString::View channel, const Function<UInt32(void *, WString &, WString &)> & uninstall, WString & problem, WString & caption);
	UInt32 ReplaceDestination(const WString & staged, const WString & path);
	UInt32 RemoveFile(const WString & path);
	bool IsLocked(UInt32 error);
	UInt32 CheckUninstallRegistration(const WString & exe, WString::View id);
	UInt32 RegisterUninstall(const Data::PropertySet & package, const WString & id, const WString & exe);
	UInt32 UnregisterUninstall(const WString & exe, const WString & folder, WString::View id, WString & problem);
}
