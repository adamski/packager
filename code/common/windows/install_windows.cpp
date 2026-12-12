#include "windows.h"
#include "../locations.h"
#include "reflex_ext/data/hash.h"

using namespace Reflex;

REFLEX_BEGIN_INTERNAL(Installer)

constexpr WString::View kUninstallerExe = L"Uninstall.exe";

UInt32 WriteFileAt(const WString & path, Data::Archive::View bytes)
{
	File::MakePath(WString(File::SplitFilename(path).a));
	auto staged = File::Detail::AcquireTempFile(Join(path, L".setup-", ToWString(System::GetProcessID())), 1024);
	if (!staged.b) return Platform::kWriteFailed;
	auto written = File::WriteBytes(staged.b, bytes) == bytes.size && staged.b->Flush(true);
	staged.b.Clear();

	auto error = written ? Platform::ReplaceDestination(staged.a, path) : Platform::kWriteFailed;
	if (error) System::Delete(staged.a);
	return error;
}

UInt32 WritePayload(const Data::PropertySet & entry, const WString & path, UInt32 & solid_id, Data::Archive & solid_data)
{
	auto size = Data::GetUInt32(entry, "size");
	auto offset = Data::GetUInt32(entry, "offset");
	auto id = Data::GetUInt32(entry, "resource");
	if (id < kFirstPayload || id > 65535 || size > kMaxPayloadFileSize) return kInvalidData;
	Data::Archive::View bytes;
	if (size)
	{
		if (solid_id != id)
		{
			if (!Platform::DecompressSolid(Resource(UInt16(id)), solid_data)) return kInvalidData;
			solid_id = id;
		}
		if (offset > solid_data.GetSize() || size > solid_data.GetSize() - offset) return kInvalidData;
		bytes = Mid(ToView(solid_data), offset, size);
	}
	if (Data::CRC32(bytes) != Data::GetUInt32(entry, "checksum")) return kInvalidData;
	return WriteFileAt(path, bytes);
}

void Record(Array<WString> & paths, const WString & path)
{
	if (!Search(paths, path)) paths.Push(path);
}

WString Destination(const Install & install, const Data::PropertySet & entry)
{
	auto folder = File::CorrectStrokes(ExpandPath(install, Data::GetWString(entry, "destination")));
	if (!folder) return {};
	return Join(File::CorrectTrailingStroke(folder), Data::GetWString(entry, "relative_path"));
}

struct StagedSlices
{
	struct File
	{
		WString target;
		Pair<WString, Reference<System::FileHandle>> temp;
		UInt64 size = 0;
		UInt32 checksum = 0;
	};

	~StagedSlices()
	{
		for (auto & file : files)
		{
			file.temp.b.Clear();
			if (file.temp.a) System::Delete(file.temp.a);
		}
	}

	Array<File> files;
};

UInt32 StageSlices(const Install & install, StagedSlices & staged, WString & problem)
{
	auto files = Data::GetPropertySetArray(install.package, "files");
	staged.files.SetSize(files.size);
	for (UInt i = install.next_file; i < files.size; ++i)
	{
		if (!Data::GetBool(files[i], "sliced") || !IsSelected(install, files[i])) continue;
		auto & output = staged.files[i];
		output.target = Destination(install, files[i]);
		if (!output.target) return kInvalidData;
	}

	Data::Archive unpacked;
	for (auto & block : Data::GetPropertySetArray(install.package, "slice_blocks"))
	{
		auto resource = Data::GetUInt32(block, "resource");
		auto slices = Data::GetUInt32Array(block, "slices");
		if (resource < kFirstPayload || resource > 65535 || slices.size % 3) return kInvalidData;
		bool loaded = false;
		for (UInt i = 0; i < slices.size; i += 3)
		{
			auto file_index = slices[i];
			if (file_index >= files.size) return kInvalidData;
			auto & output = staged.files[file_index];
			if (!output.target) continue;
			problem = output.target;
			if (!loaded)
			{
				if (!Platform::DecompressSolid(Resource(UInt16(resource)), unpacked)) return kInvalidData;
				loaded = true;
			}
			auto offset = slices[i + 1];
			auto size = slices[i + 2];
			if (offset > unpacked.GetSize() || size > unpacked.GetSize() - offset) return kInvalidData;
			if (!output.temp.b)
			{
				File::MakePath(WString(File::SplitFilename(output.target).a));
				output.temp = File::Detail::AcquireTempFile(Join(output.target, L".setup-", ToWString(System::GetProcessID())), 1024);
				if (!output.temp.b) return Platform::kWriteFailed;
			}
			auto bytes = Mid(ToView(unpacked), offset, size);
			if (File::WriteBytes(output.temp.b, bytes) != size) return Platform::kWriteFailed;
			output.size += size;
			output.checksum = Data::CRC32(bytes, output.checksum);
		}
	}

	for (UInt i = install.next_file; i < files.size; ++i)
	{
		auto & output = staged.files[i];
		if (!output.target) continue;
		problem = output.target;
		if (!output.temp.b || output.size != Data::GetUInt32(files[i], "size") || output.checksum != Data::GetUInt32(files[i], "checksum")) return kInvalidData;
		if (!output.temp.b->Flush(true)) return Platform::kWriteFailed;
		output.temp.b.Clear();
	}
	return 0;
}
REFLEX_END_INTERNAL

bool Installer::Platform::ReadReceipt(const WString & filename, Data::PropertySet & receipt)
{
	auto bytes = File::Open(filename);
	return bytes && Data::kPropertySetFormat->Decode(receipt, bytes) && Data::GetInt32(receipt, "format") == kReceiptVersion;
}

UInt32 Installer::Platform::InstallFiles(Install & install, Function<void(Float32)> progress, WString & problem)
{
	const auto & package = install.package;
	auto id = GetUTF8String(package, "app_id");
	auto folder = Join(GetSystemLocation(L"ProgramFiles"), L"/", Data::GetWString(package, "vendor"), L"/Installer/", id, L"/");
	auto receipt_path = Join(folder, kReceipt);
	if (!install.next_file && File::Exists(receipt_path))
	{
		problem = receipt_path;
		Data::PropertySet previous;
		if (!ReadReceipt(receipt_path, previous)) return kInvalidData;
		for (auto & path : Data::GetWStringArray(previous, "files")) install.installed.Push(path);
	}

	auto files = Data::GetPropertySetArray(package, "files");
	auto count = files.size;
	UInt32 solid_id = 0;
	Data::Archive solid_data;
	StagedSlices staged;
	for (; install.next_file < count; ++install.next_file)
	{
		auto & entry = files[install.next_file];
		if (!IsSelected(install, entry)) continue;
		auto path = Destination(install, entry);
		problem = path;
		if (!problem) return kInvalidData;
		if (Data::GetBool(entry, "sliced"))
		{
			if (!staged.files.GetSize())
			{
				if (auto error = StageSlices(install, staged, problem)) return error;
				problem = path;
			}
			auto & temp = staged.files[install.next_file].temp.a;
			if (auto error = Platform::ReplaceDestination(temp, problem)) return error;
			temp.Clear();
		}
		else if (auto error = WritePayload(entry, problem, solid_id, solid_data)) return error;
		Record(install.installed, problem);
		progress(Float32(install.next_file + 1) / Float32(count + 1));
	}

	if (auto shortcut = ShortcutTarget(install))
	{
		auto target = Destination(install, shortcut);
		problem = Platform::StartMenuShortcut(package);
		if (auto error = Platform::CreateShortcut(problem, target)) return error;
		Record(install.installed, problem);
		if (install.desktop)
		{
			problem = Platform::DesktopShortcut(package);
			if (auto error = Platform::CreateShortcut(problem, target)) return error;
			Record(install.installed, problem);
		}
	}

	auto uninstaller = Join(folder, kUninstallerExe);
	problem = uninstaller;
	Data::Archive unpacked_uninstaller;
	if (!Platform::DecompressSolid(Resource(kUninstaller), unpacked_uninstaller)) return kInvalidData;
	if (auto error = WriteFileAt(uninstaller, unpacked_uninstaller)) return error;
	Data::PropertySet receipt;
	Data::SetInt32(receipt, "format", kReceiptVersion);
	Data::SetWString(receipt, "product", Data::GetWString(package, "product"));
	Data::SetWString(receipt, "vendor", Data::GetWString(package, "vendor"));
	Data::SetWStringArray(receipt, "files", install.installed);
	problem = receipt_path;
	if (auto error = WriteFileAt(receipt_path, Data::EncodePropertySet(Data::kPropertySetFormat, receipt))) return error;
	if (auto error = Platform::RegisterUninstall(package, id, uninstaller))
	{
		problem = L"Uninstall registration";
		return error;
	}
	progress(1);
	return 0;
}
