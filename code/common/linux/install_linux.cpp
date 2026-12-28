#include "linux.h"
#include "../locations.h"

#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

REFLEX_USE(Reflex);

using Installer::Linux::ToUTF8;

REFLEX_BEGIN_INTERNAL(Installer)

UInt32 LastError()
{
	return errno ? UInt32(errno) : EIO;
}

void Record(Array<WString> & paths, const WString & path)
{
	if (!Search(paths, path)) paths.Push(path);
}

// Creates the folder that path is in, and records the folders that were missing for the uninstaller.
UInt32 MakeFolders(const WString & path, Array<WString> & created)
{
	for (UInt at = 1; at < path.GetSize(); ++at)
	{
		if (path[at] != L'/') continue;
		const WString folder = Left(path, at);
		if (File::Exists(folder)) continue;
		if (!File::MakeDirectory(folder)) return LastError();
		Record(created, folder);
	}
	return 0;
}

UInt32 Unpack(const WString & package, const InstallerTrailer & trailer, const WString & folder, WString & problem)
{
	const auto archive = Join(folder, L"payload.tar.xz");
	problem = archive;
	{
		auto in = Make<System::FileHandle>(package);
		auto out = Make<System::FileHandle>(archive, System::FileHandle::kModeOverwrite);
		if (!in || !out || !in->SetPosition(trailer.payload_offset)) return LastError();
		Data::Archive chunk(1024 * 1024);
		for (auto left = trailer.payload_size; left;)
		{
			const auto count = UInt(Min<UInt64>(left, chunk.GetSize()));
			if (in->Read(chunk.GetData(), count) != count || out->Write(chunk.GetData(), count) != count) return LastError();
			left -= count;
		}
		if (!out->Flush(true)) return LastError();
	}
	const auto status = Linux::Run(L"tar", { L"-xJf", archive, L"-C", folder, L"--no-same-owner" }, problem, { L"LC_ALL=C" });
	unlink(ToUTF8(archive).GetData());
	if (!status) return 0;
	const bool full = Search(problem, L"No space left on device") || Search(problem, L"Disk quota exceeded");
	return full ? UInt32(ENOSPC) : kInvalidData;
}

bool CopyFile(const WString & from, const WString & to)
{
	auto out = Make<System::FileHandle>(to, System::FileHandle::kModeOverwrite);
	return File::Copy(Make<System::FileHandle>(from), out) && out->Flush(true);
}

// Renaming over the destination leaves a running host with the copy it already loaded.
UInt32 Publish(const WString & source, const WString & dest)
{
	const auto staged = Join(dest, L".setup-", ToWString(System::GetProcessID()));
	const auto staged_utf8 = ToUTF8(staged);
	struct stat info;
	if (stat(ToUTF8(source).GetData(), &info)) return LastError();
	if ((File::Rename(source, staged) || (errno == EXDEV && CopyFile(source, staged)))
		&& !chmod(staged_utf8.GetData(), info.st_mode & 0111 ? 0755 : 0644) && File::Rename(staged, dest)) return 0;
	const auto error = LastError();
	unlink(staged_utf8.GetData());
	return error;
}

bool ReadReceipt(const WString & path, Data::PropertySet & receipt)
{
	auto bytes = File::Open(path);
	return bytes && Data::kPropertySetFormat->Decode(bytes, receipt) && Data::GetInt32(receipt, "format") == Linux::kReceiptVersion;
}

UInt32 WriteReceipt(const WString & path, const Data::PropertySet & receipt)
{
	return File::Save(path, Data::EncodePropertySet(Data::kPropertySetFormat, receipt)) ? 0 : LastError();
}

UInt32 RunScript(const Data::PropertySet & action, Key32 key, ArrayView<WString> environment, WString & problem)
{
	const WString name = Data::GetWString(action, "name");
	WString output;
	const auto status = Linux::Run(L"/bin/sh", { L"-c", Data::GetWString(action, key), name }, output, environment);
	if (!status) return 0;
	problem = Join(name, L" (exit code ", ToWString(status), L")\n", output);
	return kScriptFailed;
}

// The uninstaller is this program without the payload.
UInt32 WriteUninstaller(const WString & path, const WString & package_path, const InstallerTrailer & trailer, const Data::PropertySet & package)
{
	auto bytes = File::ReadBytes(*Make<System::FileHandle>(package_path), UInt(trailer.payload_offset));
	if (bytes.GetSize() != trailer.payload_offset) return LastError();

	Data::PropertySet manifest;
	Data::SetInt32(manifest, "format", kFormatVersion);
	Data::SetBool(manifest, "uninstaller", true);
	for (auto key : { K32("product"), K32("vendor") }) Data::SetWString(manifest, key, Data::GetWString(package, key));
	Data::PropertySet metadata;
	Data::SetBinary(metadata, "manifest", Data::EncodePropertySet(Data::kPropertySetFormat, manifest));
	Data::SetBinary(metadata, "theme", Resource(kTheme));
	const auto encoded = Data::EncodePropertySet(Data::kPropertySetFormat, metadata);
	auto tail = trailer;
	tail.payload_size = 0;
	tail.metadata_size = encoded.GetSize();
	bytes.Append(encoded);
	bytes.Append(Data::Archive::View(Reinterpret<UInt8>(&tail), sizeof(tail)));
	return File::Save(path, bytes) && !chmod(ToUTF8(path).GetData(), 0755) ? 0 : LastError();
}

UInt32 UninstallFiles(WString & problem)
{
	const auto package = Linux::PackagePath();
	const WString state = File::SplitFilename(package).a;
	const auto receipt_path = Join(state, Linux::kReceipt);
	problem = receipt_path;
	Data::PropertySet receipt;
	if (!ReadReceipt(receipt_path, receipt)) return kInvalidData;
	auto actions = Data::GetPropertySetArray(receipt, "custom");
	for (UInt i = actions.size; i; --i)
	{
		auto & action = actions[i - 1];
		if (auto error = RunScript(action, "uninstall", Data::GetWStringArray(action, "environment"), problem)) return error;
	}
	for (auto & path : Data::GetWStringArray(receipt, "files"))
	{
		problem = path;
		if (unlink(ToUTF8(path).GetData()) && errno != ENOENT) return LastError();
	}
	problem = state;
	if (!File::DeletePath(state)) return LastError();
	Array<WString> folders = Data::GetWStringArray(receipt, "folders");
	Sort(folders, [](const WString & a, const WString & b) { return a.GetSize() > b.GetSize(); });
	for (auto & folder : folders) rmdir(ToUTF8(folder).GetData());
	problem.Clear();
	return 0;
}

REFLEX_END_INTERNAL

Reflex::UInt32 Installer::Platform::InstallFiles(Install & install, Function<void(Float32)> progress, WString & problem)
{
	const auto & package = install.package;
	if (Data::GetBool(package, "uninstaller")) return UninstallFiles(problem);

	const auto package_path = Linux::PackagePath();
	InstallerTrailer trailer;
	if (!Linux::ReadTrailer(package_path, trailer)) return kInvalidData;

	const auto state = Join(GetSystemLocation(L"AppData"), L"/", Data::GetWString(package, "vendor"), L"/Installer/", GetUTF8String(package, "app_id"), L"/");
	const auto receipt_path = Join(state, Linux::kReceipt);
	Data::PropertySet receipt;
	problem = receipt_path;
	if (File::Exists(receipt_path) && !ReadReceipt(receipt_path, receipt)) return kInvalidData;
	Array<WString> installed = Data::GetWStringArray(receipt, "files");
	Array<WString> folders = Data::GetWStringArray(receipt, "folders");

	// Unpack everything first: a damaged download or a full disk then leaves the installed version alone.
	problem = state;
	if (auto error = MakeFolders(state, folders)) return error;
	const Linux::StageFolder stage(state);
	if (!stage.path) return LastError();
	if (auto error = Unpack(package_path, trailer, stage.path, problem)) return error;
	const auto uninstaller = Join(state, L"Uninstall ", Data::GetWString(package, "product"));
	problem = uninstaller;
	if (auto error = WriteUninstaller(uninstaller, package_path, trailer, package)) return error;
	progress(0.5f);

	UInt32 failure = 0;
	auto files = Data::GetPropertySetArray(package, "files");
	for (UInt i = 0; i < files.size && !failure; ++i)
	{
		auto & file = files[i];
		if (!IsSelected(install, file)) continue;
		const auto dest = Join(File::CorrectTrailingStroke(ExpandPath(install, Data::GetWString(file, "destination"))), Data::GetWString(file, "relative_path"));
		problem = dest;
		failure = MakeFolders(dest, folders);
		if (!failure) failure = Publish(Join(stage.path, ToWString(Data::GetUInt32(file, "resource"))), dest);
		if (!failure) Record(installed, dest);
		progress(0.5f + 0.5f * Float32(i + 1) / Float32(files.size + 1));
	}

	// Also after a failure, so that a retry and the uninstaller know what is already in place.
	Data::SetInt32(receipt, "format", Linux::kReceiptVersion);
	Data::SetWStringArray(receipt, "files", installed);
	Data::SetWStringArray(receipt, "folders", folders);
	const auto receipt_error = WriteReceipt(receipt_path, receipt);
	if (failure) return failure;
	problem = receipt_path;
	if (receipt_error) return receipt_error;

	auto environment = ScriptEnvironment(install);
	environment.Push(Join(L"INSTALL_UNINSTALLER=", uninstaller));
	for (auto & action : Data::GetPropertySetArray(package, "custom"))
	{
		if (!ShouldRunAction(install, action)) continue;
		if (auto error = RunScript(action, "install", environment, problem)) return error;
		auto script = Data::GetWString(action, "uninstall");
		if (!script) continue;
		auto actions = Data::AcquirePropertySetArray(receipt, "custom");
		auto id = Data::GetKey32(action, "id");
		for (UInt i = 0; i < actions->value.GetSize(); ++i)
		{
			if (Data::GetKey32(actions->value[i], "id") != id) continue;
			actions->value.Remove(i);
			break;
		}
		auto saved = Data::AddPropertySet(actions);
		Data::SetKey32(saved, "id", id);
		Data::SetWString(saved, "name", Data::GetWString(action, "name"));
		Data::SetWString(saved, "uninstall", script);
		Data::SetWStringArray(saved, "environment", environment);
		problem = receipt_path;
		if (auto error = WriteReceipt(receipt_path, receipt)) return error;
	}
	problem.Clear();
	progress(1);
	return 0;
}

Reflex::WString Installer::Platform::ErrorMessage(UInt32 error)
{
	const char * text = std::strerror(int(error));
	return Join(Data::DecodeUTF8(Data::Pack(CString::View(text))), L" (", ToWString(error), L")");
}

bool Installer::Platform::CanRetryInstall(UInt32 error)
{
	return error == ENOSPC || error == EDQUOT || error == EACCES || error == EPERM || error == EROFS;
}
