#include "linux.h"
#include "../locations.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

REFLEX_USE(Reflex);

namespace fs = std::filesystem;
using Installer::Linux::ToUTF8;
using Installer::Linux::FromUTF8;

REFLEX_BEGIN_INTERNAL(Installer)

UInt32 LastError()
{
	return errno ? UInt32(errno) : EIO;
}

struct StageFolder
{
	~StageFolder()
	{
		std::error_code ignored;
		if (!path.empty()) fs::remove_all(path, ignored);
	}

	fs::path path;
};

fs::path StateFolder(const Data::PropertySet & package)
{
	return ToUTF8(Join(Platform::GetSystemLocation(L"AppData"), L"/", Data::GetWString(package, "vendor"), L"/Installer/", GetUTF8String(package, "app_id")));
}

fs::path UninstallerPath(const Data::PropertySet & package)
{
	return StateFolder(package) / ToUTF8(Join(L"Uninstall ", Data::GetWString(package, "product")));
}

UInt32 WriteFile(const fs::path & path, Data::Archive::View bytes, mode_t mode)
{
	auto staged = path;
	staged += ".setup-" + std::to_string(getpid());
	bool written;
	{
		std::ofstream out(staged, std::ios::binary | std::ios::trunc);
		out.write(reinterpret_cast<const char *>(bytes.data), std::streamsize(bytes.size));
		out.close();
		written = bool(out);
	}
	if (!written || chmod(staged.c_str(), mode) || rename(staged.c_str(), path.c_str()))
	{
		auto error = LastError();
		unlink(staged.c_str());
		return error;
	}
	return 0;
}

// Unpacks the archive at the end of this executable. tar and xz are on every desktop distribution.
UInt32 Unpack(const fs::path & self, const Linux::Trailer & trailer, const fs::path & folder, WString & problem)
{
	const auto archive = folder / "payload.tar.xz";
	{
		std::ifstream in(self, std::ios::binary);
		std::ofstream out(archive, std::ios::binary);
		in.seekg(std::streamoff(trailer.payload_offset));
		std::vector<char> chunk(1 << 20);
		for (auto left = trailer.payload_size; left && in && out;)
		{
			const auto count = std::min<UInt64>(left, chunk.size());
			in.read(chunk.data(), std::streamsize(count));
			out.write(chunk.data(), std::streamsize(in.gcount()));
			left -= UInt64(in.gcount());
		}
		out.flush();
		if (!in || !out) return LastError();
	}
	std::string details;
	auto status = Linux::Run({ "tar", "-xJf", archive.string(), "-C", folder.string(), "--no-same-owner" }, { L"LC_ALL=C" }, &details, true);
	fs::remove(archive);
	if (!status) return 0;
	if (details.find("No space left on device") != std::string::npos || details.find("Disk quota exceeded") != std::string::npos) return ENOSPC;
	problem = Join(L"Unpacking needs tar and xz\n", FromUTF8(details));
	return kInvalidData;
}

// Renaming over the destination leaves a running host with the copy it already loaded.
UInt32 Publish(const fs::path & source, const fs::path & dest)
{
	std::error_code error;
	fs::create_directories(dest.parent_path(), error);
	if (error) return UInt32(error.value());
	struct stat info;
	if (stat(source.c_str(), &info)) return LastError();
	const mode_t mode = info.st_mode & 0111 ? 0755 : 0644;
	auto staged = dest;
	staged += ".setup-" + std::to_string(getpid());
	if (rename(source.c_str(), staged.c_str()))
	{
		if (errno != EXDEV) return LastError();
		if (!fs::copy_file(source, staged, fs::copy_options::overwrite_existing, error)) return UInt32(error.value());
	}
	if (chmod(staged.c_str(), mode) || rename(staged.c_str(), dest.c_str()))
	{
		auto failure = LastError();
		unlink(staged.c_str());
		return failure;
	}
	return 0;
}

void Record(Array<WString> & paths, const WString & path)
{
	if (!Search(paths, path)) paths.Push(path);
}

void RecordFolders(Array<WString> & folders, fs::path folder)
{
	std::error_code ignored;
	for (; folder.has_relative_path() && !fs::exists(folder, ignored); folder = folder.parent_path()) Record(folders, FromUTF8(folder.string()));
}

void RemoveEmptyFolders(Array<WString> & folders)
{
	Sort(folders, [](const WString & a, const WString & b) { return a.GetSize() > b.GetSize(); });
	for (auto & folder : folders) rmdir(ToUTF8(folder).c_str());
}

bool ReadReceipt(const fs::path & path, Data::PropertySet & receipt)
{
	auto bytes = File::Open(FromUTF8(path.string()));
	return bytes && Data::kPropertySetFormat->Decode(bytes, receipt) && Data::GetInt32(receipt, "format") == Linux::kReceiptVersion;
}

UInt32 RunScript(const Data::PropertySet & action, Key32 key, ArrayView<WString> environment, WString & problem)
{
	std::string details;
	auto name = Data::GetWString(action, "name");
	auto status = Linux::Run({ "/bin/sh", "-c", ToUTF8(Data::GetWString(action, key)), ToUTF8(name) }, environment, &details, true);
	if (!status) return 0;
	problem = Join(name, L" (exit code ", ToWString(Int32(status)), L")\n", FromUTF8(details));
	return kScriptFailed;
}

// The uninstaller is this program without the payload.
UInt32 WriteUninstaller(const fs::path & self, const Linux::Trailer & trailer, const Data::PropertySet & package)
{
	std::ifstream in(self, std::ios::binary);
	Data::Archive bytes;
	bytes.SetSize(UInt(trailer.payload_offset));
	in.read(reinterpret_cast<char *>(bytes.GetData()), std::streamsize(bytes.GetSize()));
	if (!in) return LastError();

	Data::PropertySet manifest;
	Data::SetInt32(manifest, "format", kFormatVersion);
	Data::SetBool(manifest, "uninstaller", true);
	Data::SetCString(manifest, "app_id", Data::GetCString(package, "app_id"));
	for (auto key : { K32("product"), K32("vendor"), K32("version") }) Data::SetWString(manifest, key, Data::GetWString(package, key));
	Data::PropertySet metadata;
	Data::SetBinary(metadata, "manifest", Data::EncodePropertySet(Data::kPropertySetFormat, manifest));
	Data::SetBinary(metadata, "theme", Resource(kTheme));
	auto encoded = Data::EncodePropertySet(Data::kPropertySetFormat, metadata);
	auto tail = trailer;
	tail.payload_size = 0;
	tail.metadata_size = encoded.GetSize();
	bytes.Append(encoded);
	bytes.Append(Data::Archive::View(reinterpret_cast<const UInt8 *>(&tail), sizeof(tail)));
	return WriteFile(UninstallerPath(package), bytes, 0755);
}

REFLEX_END_INTERNAL

bool Installer::Platform::DetectLocation(const Install & install, const Data::PropertySet & location, WString & path)
{
	std::string output;
	if (Linux::Run({ "/bin/sh", "-c", ToUTF8(Data::GetWString(location, "detect")), "detect" }, ScriptEnvironment(install), &output, false)) return false;
	auto text = FromUTF8(output);
	path = Trim(ToView(text));
	return true;
}

Reflex::WString Installer::Platform::CheckLocation(const Install & install, const Data::PropertySet & location)
{
	std::string output;
	if (Linux::Run({ "/bin/sh", "-c", ToUTF8(Data::GetWString(location, "check")), "check" }, ScriptEnvironment(install), &output, false)) return {};
	auto text = FromUTF8(output);
	return Trim(ToView(text));
}

Reflex::UInt32 Installer::Platform::InstallFiles(Install & install, Function<void(Float32)> progress, WString & problem)
{
	const auto & package = install.package;
	const auto self = Linux::PackagePath();
	Linux::Trailer trailer;
	if (!Linux::ReadTrailer(self, trailer)) return kInvalidData;

	const auto state = StateFolder(package);
	const auto receipt_path = state / ToUTF8(Linux::kReceipt);
	std::error_code error;
	problem = FromUTF8(state.string());
	fs::create_directories(state, error);
	if (error) return UInt32(error.value());

	Data::PropertySet receipt;
	Array<WString> obsolete;
	if (fs::exists(receipt_path, error))
	{
		problem = FromUTF8(receipt_path.string());
		if (!ReadReceipt(receipt_path, receipt)) return kInvalidData;
		if (!install.cleaned)
		{
			install.folders = Data::GetWStringArray(receipt, "folders");
			for (auto & path : Data::GetWStringArray(receipt, "files"))
			{
				if (Data::GetBool(package, "remove_previous")) obsolete.Push(path);
				else install.installed.Push(path);
			}
		}
	}

	// Unpack before removing anything: a damaged download or a full disk then leaves the installed version alone.
	StageFolder stage;
	auto pattern = (state / "stage-XXXXXX").string();
	problem = FromUTF8(state.string());
	if (!mkdtemp(pattern.data())) return LastError();
	stage.path = pattern;
	if (auto failure = Unpack(self, trailer, stage.path, problem)) return failure;
	problem = FromUTF8(UninstallerPath(package).string());
	if (auto failure = WriteUninstaller(self, trailer, package)) return failure;
	progress(0.5f);

	auto files = Data::GetPropertySetArray(package, "files");
	Array<WString> targets;
	for (auto & file : files)
	{
		WString target;
		if (IsSelected(install, file))
		{
			auto folder = ExpandPath(install, Data::GetWString(file, "destination"));
			if (!System::IsAbsolutePath(folder)) return kInvalidData;
			target = Join(File::CorrectTrailingStroke(folder), Data::GetWString(file, "relative_path"));
		}
		targets.Push(target);
	}

	if (!install.cleaned)
	{
		for (auto & target : Data::GetWStringArray(package, "remove"))
		{
			if (auto path = ExpandPath(install, target); System::IsAbsolutePath(path)) Record(obsolete, path);
		}
		for (auto & path : obsolete)
		{
			problem = path;
			fs::remove_all(ToUTF8(path), error);
			if (error) return UInt32(error.value());
		}
		install.cleaned = true;
	}

	UInt32 publish_error = 0;
	for (UInt i = 0; i < files.size; ++i)
	{
		if (!targets[i]) continue;
		problem = targets[i];
		const fs::path dest = ToUTF8(targets[i]);
		RecordFolders(install.folders, dest.parent_path());
		publish_error = Publish(stage.path / std::to_string(Data::GetUInt32(files[i], "resource")), dest);
		if (publish_error) break;
		if (!Data::GetBool(files[i], "keep")) Record(install.installed, targets[i]);
		progress(0.5f + 0.5f * Float32(i + 1) / Float32(files.size + 1));
	}
	RemoveEmptyFolders(install.folders);

	auto save_receipt = [&]()
	{
		problem = FromUTF8(receipt_path.string());
		return WriteFile(receipt_path, Data::EncodePropertySet(Data::kPropertySetFormat, receipt), 0644);
	};
	Data::SetInt32(receipt, "format", Linux::kReceiptVersion);
	Data::SetWString(receipt, "version", Data::GetWString(package, "version"));
	Data::SetWStringArray(receipt, "files", install.installed);
	Data::SetWStringArray(receipt, "folders", install.folders);
	if (publish_error)
	{
		// Saved anyway, so that the uninstaller can remove what is already in place.
		const auto failed = problem;
		save_receipt();
		problem = failed;
		return publish_error;
	}
	if (auto failure = save_receipt()) return failure;

	auto environment = ScriptEnvironment(install);
	environment.Push(Join(L"INSTALL_UNINSTALLER=", FromUTF8(UninstallerPath(package).string())));
	for (auto & action : Data::GetPropertySetArray(package, "custom"))
	{
		if (!ShouldRunAction(install, action)) continue;
		if (auto failure = RunScript(action, "install", environment, problem))
		{
			if (Data::GetBool(action, "required", true)) return failure;
			// The first line names the action and exit code, which only helps with a required action.
			auto line = Search(problem, L'\n');
			auto details = line ? Trim(Mid(ToView(problem), line.value + 1)) : WString::View();
			install.notes.Append(Join(Data::GetWString(action, "desc"), L": not done\n", details, L"\n\n"));
			continue;
		}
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
		Data::SetBool(saved, "required", Data::GetBool(action, "required", true));
		Data::SetWStringArray(saved, "environment", environment);
		if (auto failure = save_receipt()) return failure;
	}
	problem.Clear();
	progress(1);
	return 0;
}

Reflex::UInt32 Installer::Platform::UninstallFiles(Install & install, WString & problem)
{
	const auto state = Linux::PackagePath().parent_path();		// XDG_DATA_HOME can differ from when it was installed
	const auto receipt_path = state / ToUTF8(Linux::kReceipt);
	Data::PropertySet receipt;
	problem = FromUTF8(receipt_path.string());
	if (!ReadReceipt(receipt_path, receipt)) return kInvalidData;
	auto actions = Data::GetPropertySetArray(receipt, "custom");
	for (UInt i = actions.size; i; --i)
	{
		auto & action = actions[i - 1];
		if (auto error = RunScript(action, "uninstall", Data::GetWStringArray(action, "environment"), problem); error && Data::GetBool(action, "required", true)) return error;
	}
	for (auto & path : Data::GetWStringArray(receipt, "files"))
	{
		problem = path;
		if (unlink(ToUTF8(path).c_str()) && errno != ENOENT) return LastError();
	}
	Array<WString> folders = Data::GetWStringArray(receipt, "folders");
	RemoveEmptyFolders(folders);
	std::error_code error;
	problem = FromUTF8(state.string());
	fs::remove_all(state, error);
	if (error) return UInt32(error.value());
	rmdir(state.parent_path().c_str());
	problem.Clear();
	return 0;
}

Reflex::WString Installer::Platform::ErrorMessage(UInt32 error)
{
	return Join(FromUTF8(std::strerror(int(error))), L" (", ToWString(error), L")");
}

bool Installer::Platform::CanRetryInstall(UInt32 error)
{
	return error == ENOSPC || error == EDQUOT || error == EACCES || error == EPERM || error == EROFS;
}
