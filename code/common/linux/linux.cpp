#include "linux.h"
#include "../locations.h"

#include <stdlib.h>
#include <unistd.h>

REFLEX_USE(Reflex);

Installer::Linux::StageFolder::StageFolder(const WString & parent)
{
	auto pattern = ToUTF8(Join(File::CorrectTrailingStroke(parent), L".stage-XXXXXX"));
	if (mkdtemp(pattern.GetData())) path = Join(Data::DecodeUTF8(Data::Pack(pattern)), L"/");
}

Installer::Linux::StageFolder::~StageFolder()
{
	if (path) File::DeletePath(path);
}

Reflex::CString Installer::Linux::ToUTF8(WString::View text)
{
	auto bytes = Data::EncodeUTF8(text);
	return Data::Unpack<CString::View>(bytes);
}

Reflex::WString Installer::Linux::PackagePath()
{
	auto path = Data::DecodeUTF8(System::GetEnvironmentVariable("REFLEX_SETUP_PACKAGE"));
	return path ? path : System::GetExecutablePath();
}

bool Installer::Linux::ReadTrailer(const WString & package, InstallerTrailer & trailer)
{
	auto file = Make<System::FileHandle>(package);
	const auto size = file->GetSize();
	return size >= sizeof(trailer) && file->SetPosition(size - sizeof(trailer))
		&& file->Read(&trailer, sizeof(trailer)) == sizeof(trailer)
		&& MemCompare(trailer.magic, INSTALLER_MAGIC, sizeof(trailer.magic))
		&& trailer.wizard_offset < trailer.payload_offset && trailer.payload_size <= size && trailer.metadata_size <= size
		&& trailer.payload_offset + trailer.payload_size + trailer.metadata_size + sizeof(trailer) == size;
}

Reflex::Int32 Installer::Linux::Run(const WString & tool, ArrayView<WString> args, WString & output, ArrayView<WString> environment)
{
	auto log = File::AcquireTempFile(L"reflex-installer-");
	if (!log.b)
	{
		output = L"Could not create an installation log.";
		return -1;
	}
	Array<WString> command = environment;
	command.Push(tool);
	for (auto & arg : args) command.Push(arg);
	auto process = System::Process::Create(L"/usr/bin/env", command, { .std_out = log.b.Adr(), .std_err = log.b.Adr() });
	if (process) process->Wait();
	output = Data::DecodeUTF8(File::ReadBytes(Make<System::FileHandle>(log.a, System::FileHandle::kModeRead, System::FileHandle::kLockNone)));
	// Not DeleteTempFile: it fails while an application that the script started holds the file.
	log.b.Clear();
	unlink(ToUTF8(log.a).GetData());
	const auto status = process ? process->GetExitCode() : Optional<Int32>{};
	return status ? status.value : -1;
}

// Everything is per user, in the folders hosts and desktops search by default.
Reflex::WString Installer::Platform::GetSystemLocation(WString::View id)
{
	auto home = Data::DecodeUTF8(System::GetEnvironmentVariable("HOME"));
	File::Detail::RemoveTrailingStroke(home);
	auto data = Data::DecodeUTF8(System::GetEnvironmentVariable("XDG_DATA_HOME"));
	if (!System::IsAbsolutePath(data)) data = Join(home, L"/.local/share");
	if (id == L"Home") return home;
	if (id == L"AppData") return data;
	if (id == L"ProgramFiles") return Join(home, L"/.local/lib");
	if (id == L"Bin") return Join(home, L"/.local/bin");
	return {};
}

Reflex::Data::Archive::View Installer::Resource(UInt16 id)
{
	static const auto metadata = []()
	{
		Data::PropertySet output;
		const auto package = Linux::PackagePath();
		InstallerTrailer trailer;
		if (!Linux::ReadTrailer(package, trailer)) return output;
		auto file = Make<System::FileHandle>(package);
		file->SetPosition(trailer.payload_offset + trailer.payload_size);
		Data::kPropertySetFormat->Decode(File::ReadBytes(*file, UInt(trailer.metadata_size)), output);
		return output;
	}();
	switch (id)
	{
	case kPackageManifest: return Data::GetBinary(metadata, "manifest");
	case kLicense: return Data::GetBinary(metadata, "license");
	case kTheme: return Data::GetBinary(metadata, "theme");
	}
	return {};
}
