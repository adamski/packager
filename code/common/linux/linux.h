#pragma once

#include "../install.h"

#include <filesystem>
#include <string>
#include <vector>

// A packaged installer is the launcher (code/launcher/linux) followed by
//   wizard    the installer_template executable
//   payload   tar.xz holding one entry per payload file, named by its resource number
//   metadata  PropertySet with the manifest, license and theme
//   Trailer
// The uninstaller left on the machine has the same layout with an empty payload.
namespace Installer::Linux
{
	constexpr char kMagic[8] = { 'R', 'F', 'X', 'S', 'E', 'T', 'U', 'P' };
	constexpr WString::View kReceipt = L"files.dat";
	constexpr Int32 kReceiptVersion = 1;

	struct Trailer
	{
		UInt64 wizard_offset;
		UInt64 payload_offset;
		UInt64 payload_size;
		UInt64 metadata_size;
		char glibc[16];			// the oldest version the wizard runs on, for the launcher
		char magic[8];
	};

	std::string ToUTF8(WString::View text);
	WString FromUTF8(const std::string & text);
	std::filesystem::path PackagePath();		// the launcher runs the wizard from memory, so not the running program
	bool ReadTrailer(const std::filesystem::path & file, Trailer & trailer);

	// Runs a program with extra "NAME=value" variables. Returns its exit code, or -1 when it could not start.
	int Run(const std::vector<std::string> & args, ArrayView<WString> environment, std::string * output, bool errors);
}
