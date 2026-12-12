#include "macos.h"
#include "../locations.h"

REFLEX_USE(Reflex);

bool Installer::Platform::IsMacDestination(WString::View path)
{
	if (path.size < 2 || path.GetFirst() != L'/' || Search(path, L"//")) return false;
	for (auto part : Split(File::RemoveTrailingStroke(Mid(path, 1)), L'/'))
	{
		if (!IsPathComponent(part)) return false;
	}
	return true;
}

Reflex::WString Installer::Platform::GetSystemLocation(WString::View id)
{
	if (id == L"ProgramFiles") return L"/Applications";
	if (id == L"AppData") return GetApplicationDataPath();
	if (id == L"AudioPlugIns") return L"/Library/Audio/Plug-Ins";
	return {};
}

Reflex::WString Installer::Platform::ResourceFolder()
{
	auto executable = System::GetExecutablePath();
	return File::ResolveIncludePath(File::SplitFilename(executable).a, L"../Resources/InstallerPayload/");
}

Reflex::Data::Archive::View Installer::Resource(UInt16 id)
{
	// The wizard only loads metadata here. The archive files are streamed by ditto.
	const auto folder = Platform::ResourceFolder();
	static const auto manifest = File::Open(Join(folder, ToWString(kPackageManifest)));
	static const auto license = File::Open(Join(folder, ToWString(kLicense)));
	if (id == kPackageManifest) return manifest;
	if (id == kLicense) return license;
	if (id == kTheme)
	{
		static const auto theme = File::Open(Join(folder, ToWString(kTheme)));
		return theme;
	}
	return {};
}

Reflex::Int32 Installer::Platform::Run(const WString & tool, ArrayView<WString> args, WString * details, const Function<void(UInt)> & progress)
{
	Pair<WString, Reference<System::FileHandle>> log;
	if (details)
	{
		log = File::AcquireTempFile(L"reflex-installer-");
		if (!log.b)
		{
			*details = L"Could not create an installation log.";
			return -1;
		}
	}
	auto process = System::Process::Create(tool, args, { .std_err = details ? log.b.Adr() : nullptr });
	constexpr WString::View kComplete = L"REFLEX_INSTALL_ITEM_COMPLETE";
	auto poll = [&]()
	{
		auto reader = Make<System::FileHandle>(log.a, System::FileHandle::kModeRead, System::FileHandle::kLockNone);
		auto output = Data::DecodeUTF8(File::ReadBytes(reader));
		if (progress)
		{
			UInt count = 0;
			WString message;
			for (auto line : Split(output, L'\n'))
			{
				if (line == kComplete) ++count;
				else if (line) message.Append(Join(line, L"\n"));
			}
			progress(count);
			*details = std::move(message);
		}
		else *details = std::move(output);
	};
	if (process)
	{
		if (details && progress)
		{
			while (!process->Completed())
			{
				poll();
				System::SuspendThread(100);
			}
		}
		process->Wait();
	}
	if (details)
	{
		poll();
		File::DeleteTempFile(log);
		if (!process) *details = Join(L"Could not start ", tool);
	}
	auto status = process ? process->GetExitCode() : Optional<Int32>{};
	return status ? status.value : -1;
}
