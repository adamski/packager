#include "../package_platform.h"
#include "pe_writer.h"
#include "../../common/windows/windows.h"
#include "reflex_ext/data/hash.h"
#include "packager_resources.cpp"

using namespace Reflex;
using namespace Installer::Packaging;

REFLEX_BEGIN_INTERNAL(Installer)

bool RelativeFilePath(WString::View path)
{
	if (!path || path.GetFirst() == L'/' || Search(path, L':')) return false;
	for (auto part : Split(path, L'/'))
	{
		if (!IsPathComponent(part)) return false;
	}
	return true;
}

void FlushSolid(const AddPackageResource & add_resource, UInt & resource, Data::Archive & solid)
{
	auto compressed = Platform::CompressSolid(solid);
	Require(compressed.GetSize() != 0, "Cannot compress the solid LZMS block");
	add_resource(UInt16(resource++), compressed);
	solid.SetSize(0);
}

void AddSolidFile(const AddPackageResource & add_resource, Data::PropertySet & file, UInt & resource,
	Data::Archive & solid, const WString & source)
{
	auto bytes = ReadFileBytes(source);
	auto size = bytes.GetSize();
	if (solid.GetSize() && solid.GetSize() + size > Platform::kMaxSolidBlockSize) FlushSolid(add_resource, resource, solid);
	Require(resource <= 65535, "There are too many payload resources");
	Data::SetUInt32(file, "resource", resource);
	Data::SetUInt32(file, "offset", size ? solid.GetSize() : 0);
	Data::SetUInt32(file, "size", size);
	Data::SetUInt32(file, "checksum", Data::CRC32(bytes));

	if (size > Platform::kMaxSolidBlockSize) FlushSolid(add_resource, resource, bytes);
	else solid.Append(bytes);
}

void AddSolidGroup(const AddPackageResource & add_resource, Data::PropertySetArray & files,
	Data::PropertySetArray & blocks, UInt & resource, ArrayView<Pair<UInt, WString>> sources)
{
	constexpr UInt kSliceSize = 1024 * 1024;
	struct Input
	{
		Reference<System::FileHandle> file;
		UInt remaining;
		UInt32 checksum = 0;
	};
	Array<Input> inputs;
	UInt longest = 0;
	for (auto & source : sources)
	{
		auto file = Make<System::FileHandle>(source.b);
		Require(bool(file), Join("Cannot open ", ToCString(source.b)));
		auto size = file->GetSize();
		Require(size <= kMaxPayloadFileSize, Join("File exceeds the package limit ", ToCString(source.b)));
		inputs.Push(Input{ file, UInt(size) });
		longest = Max(longest, UInt(size));
		auto & entry = *files.value[source.a];
		Data::SetUInt32(entry, "size", UInt(size));
		if (size) Data::SetBool(entry, "sliced", true);
		else Data::SetUInt32(entry, "resource", kFirstPayload);
	}

	Data::Archive solid;
	Array<UInt32> slices;
	auto flush = [&]()
	{
		Require(resource <= 65535, "There are too many payload resources");
		auto block = Data::AddPropertySet(blocks);
		Data::SetUInt32(block, "resource", resource);
		Data::SetUInt32Array(block, "slices", slices);
		FlushSolid(add_resource, resource, solid);
		slices.Clear();
	};
	for (UInt offset = 0; offset < longest; offset += kSliceSize)
	{
		for (UInt i = 0; i < sources.size; ++i)
		{
			auto & input = inputs[i];
			if (!input.remaining) continue;
			auto length = Min(input.remaining, kSliceSize);
			auto bytes = File::ReadBytes(input.file, length);
			Require(bytes.GetSize() == length, Join("Cannot read ", ToCString(sources[i].b)));
			if (solid.GetSize() + length > Platform::kMaxSolidBlockSize) flush();
			slices.Push(sources[i].a);
			slices.Push(solid.GetSize());
			slices.Push(length);
			solid.Append(bytes);
			input.checksum = Data::CRC32(bytes, input.checksum);
			input.remaining -= length;
		}
		flush();
	}
	for (UInt i = 0; i < sources.size; ++i) Data::SetUInt32(*files.value[sources[i].a], "checksum", inputs[i].checksum);
}

void AddTree(const WString & source, WString::View relative, ArrayView<CString> types, ArrayView<WString> exclusions,
	const Function<void(const WString &, WString::View)> & add_file)
{
	auto [folders, files] = File::List(source, true);
	for (auto & folder : folders)
	{
		AddTree(Join(source, folder.key), Join(relative, folder.key), types, exclusions, add_file);
	}
	for (auto & file : files)
	{
		auto path = Join(relative, file.key);
		bool excluded = bool(Search<CaseInsensitive>(exclusions, path));
		for (auto & type : types)
		{
			if (File::CheckExtension(file.key, ToWString(type))) excluded = true;
		}
		if (!excluded) add_file(Join(source, file.key), path);
	}
}

REFLEX_END_INTERNAL

const CString::View Installer::Platform::kPackagePlatform = "windows";

void Installer::Platform::Pack(Data::PropertySet & manifest, const Data::PropertySet & cfg, const Data::PropertySet & platform, const Data::PropertySet & args,
	const Function<WString(CString::View)> & expand_build_path, const WString & output, System::FileHandle & out)
{
	auto files = Data::GetPropertySetArray(platform, "files");
	auto license = expand_build_path(Required(cfg, "license"));
	auto theme = PackTheme(expand_build_path(Required(cfg, "theme_path")));
	Require(File::CheckExtension(output, L"exe"), "Choose an output EXE");
	auto [output_folder, output_name] = File::SplitFilename(output);
	File::MakePath(WString(output_folder));
	auto staging = Join(output_folder, L".installer-", ToWString(System::GetProcessID()), L".exe");
	Require(File::Save(staging, File::Extract(Packager::installer_template)), "Cannot extract the installer template");

	try
	{
		Data::Archive icon;
		if (auto path = Data::GetCString(platform, "icon")) icon = ReadFileBytes(expand_build_path(path));
		UInt count = 0;
		EmbedWindowsPackage(staging, icon, [&](const AddPackageResource & add_resource)
		{
			Data::SetBool(manifest, "upgrade_inno_in_place", Data::GetBool(platform, "upgrade_inno_in_place"));
			if (auto inno_id = GetUTF8String(platform, "replaces_inno"))
			{
				Require(IsPathComponent(inno_id), "replaces_inno needs the AppId of the Inno Setup installer");
				Data::SetWString(manifest, "replaces_inno", inno_id);
			}

			auto payload = Data::AcquirePropertySetArray(manifest, "files");
			Map<UInt, Array<Pair<UInt, WString>>> groups;
			UInt resource = kFirstPayload;
			Data::Archive solid;
			for (auto & file : files)
			{
				auto component = Data::GetKey32(file, "component");
				auto source = expand_build_path(Required(file, "src"));
				auto destination = ConfigPath(Required(file, "dest"));
				auto expanded = ExpandPath(destination, manifest);
				Require(System::IsAbsolutePath(expanded), Join("Invalid destination or variable: ", ToCString(destination)));
				if (expanded.GetSize() > 3)
				{
					auto relative = File::RemoveTrailingStroke(Mid(expanded, 3));
					Require(RelativeFilePath(relative), Join("Invalid destination: ", ToCString(destination)));
				}
				Require(!Data::GetBool(file, "start_menu"), "Replace start_menu with custom shortcut actions (see example/installer.cfg)");
				auto group = Data::GetInt32(file, "solid_group");
				Require(group >= 0, "solid_group must be a positive integer");
				const bool directory = source.GetLast() == L'/';

				auto add_file = [&](const WString & filename, WString::View relative)
				{
					auto index = payload->value.GetSize();
					auto entry = Data::AddPropertySet(payload);
					Data::SetWString(entry, "destination", destination);
					Data::SetWString(entry, "relative_path", relative);
					Data::SetKey32(entry, "component", component);
					Data::SetBool(entry, "keep", Data::GetBool(file, "keep"));
					if (Data::GetBool(file, "newer_only"))
					{
						auto version = Platform::GetFileVersion(filename);
						Require(version != 0, Join("newer_only needs a file with version information: ", ToCString(filename)));
						Data::SetUInt32(entry, "version_high", UInt32(version >> 32));
						Data::SetUInt32(entry, "version_low", UInt32(version));
					}
					if (group) groups.Acquire(UInt(group)).Push(Pair<UInt, WString>{ index, filename });
					else AddSolidFile(add_resource, entry, resource, solid, filename);
				};
				if (directory)
				{
					Require(File::IsDirectory(WString(File::RemoveTrailingStroke(source))), Join("Expected a directory ", ToCString(source)));
					if (auto required = Data::GetCString(file, "require"))
					{
						auto relative = ConfigPath(required);
						Require(RelativeFilePath(relative) && File::Exists(Join(source, relative)), Join("Missing bundle entry ", required));
					}

					auto types = Data::GetCStringArray(file, "exclude_types");
					for (auto & type : types)
					{
						Require(bool(type) && !Search(type, '.') && !Search(type, '*') && !Search(type, '?')
							&& !Search(type, '/') && !Search(type, '\\'), "exclude_types needs bare file extensions");
					}
					Array<WString> exclusions;
					for (auto & path : Data::GetCStringArray(file, "exclude"))
					{
						auto relative = ConfigPath(path);
						Require(RelativeFilePath(relative) && !Search(relative, L'*') && !Search(relative, L'?'),
							"exclude needs file paths relative to src");
						exclusions.Push(std::move(relative));
					}
					AddTree(source, {}, types, exclusions, add_file);
				}
				else
				{
					add_file(source, File::SplitFilename(source).b);
				}
			}
			Require(bool(payload->value), "The installer contains no files");
			for (auto & group : groups)
			{
				const auto & sources = group.value;
				if (sources.GetSize() == 1)
				{
					const auto & source = sources.GetFirst();
					AddSolidFile(add_resource, *payload->value[source.a], resource, solid, source.b);
				}
				else
				{
					if (solid.GetSize()) FlushSolid(add_resource, resource, solid);
					AddSolidGroup(add_resource, payload, Data::AcquirePropertySetArray(manifest, "slice_blocks"), resource, sources);
				}
			}
			if (solid.GetSize()) FlushSolid(add_resource, resource, solid);
			add_resource(kLicense, ReadFileBytes(license));
			add_resource(kTheme, theme);
			// A signed copy of uninstaller_template.exe. It cannot be signed later, inside the setup EXE.
			auto uninstaller_arg = Data::GetCString(args, "uninstaller");
			auto uninstaller = Platform::CompressSolid(uninstaller_arg
				? ReadFileBytes(Path(System::GetCurrentDirectory(), uninstaller_arg))
				: File::Extract(Packager::uninstaller_template));
			Require(uninstaller.GetSize() != 0, "Cannot compress the uninstaller");
			add_resource(kUninstaller, uninstaller);
			add_resource(kPackageManifest, Data::EncodePropertySet(Data::kPropertySetFormat, manifest));
			count = payload->value.GetSize();
		});
		Require(File::Rename(staging, output), Join("Cannot publish ", ToCString(output)));
		File::WriteLine(out, Join(L"Created ", output, L" with ", ToWString(count), L" payload files"));
	}
	catch (...)
	{
		File::Delete(staging);
		throw;
	}
}
