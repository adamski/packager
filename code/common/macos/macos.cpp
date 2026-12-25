#include "macos.h"
#include "../locations.h"

#include <cstdlib>
#include <pwd.h>
#include <unistd.h>

REFLEX_USE(Reflex);

// The person installing, also when setup was started with sudo.
static uid_t SessionUser()
{
	auto sudo = geteuid() == 0 ? std::getenv("SUDO_UID") : nullptr;
	return sudo ? uid_t(std::strtoul(sudo, nullptr, 10)) : geteuid();
}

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
	if (id == L"Home")
	{
		auto user = getpwuid(SessionUser());
		if (!user) return {};
		return Data::DecodeUTF8(Data::Pack(CString::View(user->pw_dir, RawStringLength(user->pw_dir))));
	}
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

Reflex::Int32 Installer::Platform::Run(const WString & tool, ArrayView<WString> args, WString * output, WString * errors, const Function<void()> & poll)
{
	using TempFile = Pair<WString, Reference<System::FileHandle>>;
	TempFile out, err;
	for (auto & [text, file] : { Pair<WString *, TempFile *>{ output, &out }, Pair<WString *, TempFile *>{ errors, &err } })
	{
		if (!text) continue;
		*file = File::AcquireTempFile(L"reflex-installer-");
		if (file->b) continue;
		*text = L"Could not create an installation log.";
		return -1;
	}
	auto process = System::Process::Create(tool, args, { .std_out = output ? out.b.Adr() : nullptr, .std_err = errors ? err.b.Adr() : nullptr });
	if (process)
	{
		while (poll && !process->Completed())
		{
			poll();
			System::SuspendThread(100);
		}
		process->Wait();
	}
	for (auto & [text, file] : { Pair<WString *, TempFile *>{ output, &out }, Pair<WString *, TempFile *>{ errors, &err } })
	{
		if (!text) continue;
		// The handle the tool writes to is still open.
		auto reader = Make<System::FileHandle>(file->a, System::FileHandle::kModeRead, System::FileHandle::kLockNone);
		*text = Data::DecodeUTF8(File::ReadBytes(reader));
		// File::DeleteTempFile needs a lock that NSTask can still hold.
		const auto path = Data::EncodeUTF8(file->a);
		unlink(CString(Data::Unpack<CString::View>(path)).GetData());
	}
	if (!process && errors) *errors = Join(L"Could not start ", tool);
	const auto status = process ? process->GetExitCode() : Optional<Int32>{};
	return status ? status.value : -1;
}

Reflex::Int32 Installer::Platform::RunAsUser(const WString & tool, ArrayView<WString> args, WString * output, WString * errors, const Function<void()> & poll)
{
	auto user = SessionUser();
	if (geteuid() == user) return Run(tool, args, output, errors, poll);
	Array<WString> command = { L"-H", L"-u", Join(L"#", ToWString(UInt32(user))), tool };
	command.Append(args);
	return Run(L"/usr/bin/sudo", command, output, errors, poll);
}
