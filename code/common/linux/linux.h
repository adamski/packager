#pragma once

#include "../install.h"
#include "trailer.h"

namespace Installer::Linux
{
	constexpr WString::View kReceipt = L"files.dat";
	constexpr Int32 kReceiptVersion = 1;

	// A new hidden folder inside parent, deleted with this object. The path is empty when it could not be created.
	struct StageFolder
	{
		explicit StageFolder(const WString & parent);
		~StageFolder();

		WString path;
	};

	CString ToUTF8(WString::View text);
	WString PackagePath();		// the launcher runs the wizard from memory, so not the running program
	bool ReadTrailer(const WString & package, InstallerTrailer & trailer);
	Int32 Run(const WString & tool, ArrayView<WString> args, WString & output, ArrayView<WString> environment = {});
}
