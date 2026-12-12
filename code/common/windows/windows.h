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

	WString StartMenuShortcut(const Data::PropertySet & package);
	WString DesktopShortcut(const Data::PropertySet & package);
	UInt32 CreateShortcut(const WString & path, const WString & exe);
	UInt32 ReplaceDestination(const WString & staged, const WString & path);
	UInt32 RemoveFile(const WString & path);
	bool IsLocked(UInt32 error);
	UInt32 CheckUninstallRegistration(const WString & exe, WString::View id);
	UInt32 RegisterUninstall(const Data::PropertySet & package, const WString & id, const WString & exe);
	UInt32 UnregisterUninstall(const WString & exe, const WString & folder, WString::View id, WString & problem);
}
