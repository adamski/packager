#include "package.h"
#include "package_platform.h"

using namespace Reflex;

void Installer::Packaging::Require(bool condition, CString::View message)
{
	if (!condition) throw CString(message);
}

CString::View Installer::Packaging::Required(const Data::PropertySet & cfg, CString::View key)
{
	auto value = Data::GetCString(cfg, Key32(key));
	Require(bool(value), Join("Missing config field ", key));
	return value;
}

WString Installer::Packaging::Path(WString::View base, CString::View value)
{
	return File::ResolveIncludePath(base, File::CorrectStrokes(Data::DecodeUTF8(Data::Pack(value))));
}

WString Installer::Packaging::ConfigPath(CString::View value)
{
	Require(!Search(value, '\\') && !Search(value, '\n') && !Search(value, '\r'),
		Join("Installer cfg paths must use forward slashes and fit on one line: ", value));
	return Data::DecodeUTF8(Data::Pack(value));
}

Data::Archive Installer::Packaging::ReadFileBytes(const WString & filename)
{
	auto file = Make<System::FileHandle>(filename);
	Require(bool(file), Join("Cannot open ", ToCString(filename)));
	auto size = file->GetSize();
	Require(size <= kMaxPayloadFileSize, Join("File exceeds the package limit ", ToCString(filename)));
	auto bytes = File::ReadBytes(*file, UInt(size));
	Require(bytes.GetSize() == size, Join("Cannot read ", ToCString(filename)));
	return bytes;
}

Data::Archive Installer::Packaging::PackTheme(const WString & folder)
{
	const auto root = File::CorrectTrailingStroke(folder);
	const auto styles = Join(root, L"styles.glx");
	Require(File::Exists(styles) && !File::IsDirectory(styles), Join("Missing theme stylesheet: ", ToCString(styles)));
	Data::PropertySet theme;
	auto assets = Data::AcquirePropertySetArray(theme, "assets");
	auto add_tree = [&](WString::View relative, auto && add_tree) -> void
	{
		auto [folders, files] = File::List(Join(root, relative), true);
		for (auto & child : folders) add_tree(Join(relative, child.key), add_tree);
		for (auto & file : files)
		{
			auto path = Join(relative, file.key);
			auto asset = Data::AddPropertySet(assets);
			Data::SetWString(asset, "path", path);
			Data::SetBinary(asset, "data", ReadFileBytes(Join(root, path)));
		}
	};
	add_tree({}, add_tree);
	return Data::EncodePropertySet(Data::kPropertySetFormat, theme);
}

static UInt64 MeasureSize(const WString & path)
{
	if (!File::IsDirectory(path))
	{
		auto file = Make<System::FileHandle>(path);
		return file ? file->GetSize() : 0;
	}
	UInt64 total = 0;
	auto root = File::CorrectTrailingStroke(path);
	auto [folders, files] = File::List(root, true);
	for (auto & item : files) total += MeasureSize(Join(root, item.key));
	for (auto & item : folders) total += MeasureSize(Join(root, item.key));
	return total;
}

static void SetIdentity(Data::PropertySet & target, const Data::PropertySet & entry, const Data::KeyMap & keymap, Array<Key32> & ids)
{
	auto id = Data::GetKey32(entry, "id");
	Installer::Packaging::Require(IsSet(id), "Expected an unquoted id");
	auto name = Data::GetKey(keymap, id);
	Installer::Packaging::Require(!Search(ids, id), Join("Duplicate id ", name));
	ids.Push(id);
	Data::SetKey32(target, "id", id);
	auto spelling = Data::DecodeUTF8(Data::Pack(name));
	auto desc = Data::GetCString(entry, "desc");
	Data::SetWString(target, "name", spelling);
	Data::SetWString(target, "desc", desc ? Data::DecodeUTF8(Data::Pack(desc)) : spelling);
}

void Installer::Packaging::MakeManifest(Data::PropertySet & manifest, const Data::PropertySet & cfg, const Data::PropertySet & platform)
{
	Data::SetInt32(manifest, "format", kFormatVersion);
	for (auto key : { CString::View("product"), CString::View("vendor"), CString::View("version"), CString::View("app_id") })
	{
		auto text = Required(cfg, key);
		auto value = Data::DecodeUTF8(Data::Pack(text));
		if (key != "version") Require(IsPathComponent(value) && !Search(value, L':'), "Invalid product metadata");
		if (key == "app_id") Data::SetCString(manifest, Key32(key), text);
		else Data::SetWString(manifest, Key32(key), value);
	}
	for (auto key : { K32("welcome"), K32("components_text") })
	{
		auto text = GetUTF8String(platform, key);
		if (!text) text = GetUTF8String(cfg, key);
		if (text) Data::SetWString(manifest, key, Replace(text, L"\\n", L"\n"));
	}
	auto manifest_locations = Data::AcquirePropertySetArray(manifest, "locations");
	auto keymap = Data::GetKeyMap(cfg);
	Array<Key32> location_ids;
	for (auto & location : Data::GetPropertySetArray(platform, "locations"))
	{
		auto target = Data::AddPropertySet(manifest_locations);
		SetIdentity(target, location, keymap, location_ids);
		auto name = Data::GetWString(target, "name");
		Require(name != L"Product" && name != L"Vendor" && !Platform::GetSystemLocation(name), Join("Reserved location ", ToCString(name)));
		Data::SetWString(target, "path", ConfigPath(Required(location, "path")));
		Data::SetBool(target, "editable", Data::GetBool(location, "editable"));
		if (auto text = GetUTF8String(location, "if_missing")) Data::SetWString(target, "if_missing", text);
	}
	for (auto & location : Data::GetPropertySetArray(manifest, "locations"))
	{
		auto path = Data::GetWString(location, "path");
		Require(bool(ExpandPath(path, manifest)), Join("Invalid location path or variable: ", ToCString(path)));
	}

	auto manifest_components = Data::AcquirePropertySetArray(manifest, "components");
	Array<Key32> ids;
	for (auto & component : Data::GetPropertySetArray(platform, "components"))
	{
		auto target = Data::AddPropertySet(manifest_components);
		SetIdentity(target, component, keymap, ids);
		Data::SetBool(target, "optional", Data::GetBool(component, "optional"));
		Data::SetBool(target, "default", Data::GetBool(component, "default", true));
		for (auto key : { K32("group"), K32("details") })
		{
			if (auto text = GetUTF8String(component, key)) Data::SetWString(target, key, text);
		}
	}
	auto validate_filter = [](const Data::PropertySet & entry, Address expected)
	{
		for (auto & field : entry.Iterate())
		{
			if (field.key.id == K32("component") || field.key.id == K32("components"))
				Require(field.key == expected, "Use component: Core; for files and components: [Core]; for custom actions");
		}
	};
	for (auto & file : Data::GetPropertySetArray(platform, "files"))
	{
		validate_filter(file, MakeAddress<Data::Key32Property>("component"));
		auto component = Data::GetKey32(file, "component");
		Require(IsUnset(component) || Search(ids, component), Join("Unknown component ", Data::GetKey(keymap, component)));
	}
	for (auto & action : Data::GetPropertySetArray(platform, "custom"))
	{
		validate_filter(action, MakeAddress<Data::ArrayOfKey32Property>("components"));
		for (auto component : Data::GetKey32Array(action, "components"))
			Require(bool(Search(ids, component)), Join("Unknown component ", Data::GetKey(keymap, component)));
	}
}

void Installer::Pack(const Data::PropertySet & args, System::FileHandle & out, bool output_path_only)
{
	using namespace Packaging;

	Require(!args.QueryProperty<Data::CStringProperty>(K32("output")) && !Data::GetBool(args, "output"),
		"Use --output-folder to select an output folder and output_filename in the installer cfg to name the installer");
	Require(!args.QueryProperty<Data::CStringProperty>(K32("print-output-path")) && !Data::GetBool(args, "print-output-path"),
		"Use packager get-output-path to resolve the installer path");
	Require(!Data::GetBool(args, "output-folder"), "Specify a folder after --output-folder");
	auto cwd = System::GetCurrentDirectory();
	auto config_path = Data::GetCString(args, "path", Data::GetCString(args, "value"));
	Require(bool(config_path), "Specify an installer cfg as the first argument or with --path");
	auto path = Path(cwd, config_path);
	Data::PropertySet cfg;
	Require(Data::kPropertySheetFormat->Decode(ReadFileBytes(path), cfg), Join("Invalid installer cfg ", ToCString(path)));
	// CI builds every version from one cfg.
	if (auto version = Data::GetCString(args, "version")) Data::SetCString(cfg, "version", version);
	Require(!Data::GetCString(args, "artifacts") && !Data::GetCString(args, "factory"), "Set build paths in the installer cfg");
	auto platform_name = Data::GetCString(args, "platform", Platform::kPackagePlatform);
	Require(platform_name == Platform::kPackagePlatform, Join("Native packaging is unavailable for ", platform_name));
	auto platform = Data::GetPropertySet(cfg, Key32(platform_name));
	Require(bool(platform), Join("Missing installer settings for ", platform_name));
	Require(Data::GetPropertySetArray(platform, "files") && Data::GetPropertySetArray(platform, "components"),
		"The installer config needs components and files");
	Data::PropertySet manifest;
	MakeManifest(manifest, cfg, *platform);
	auto expand_build_path = [&manifest, folder = File::SplitFilename(path).a](CString::View value)
	{
		auto expanded = ExpandPath(ConfigPath(value), manifest);
		Require(bool(expanded), Join("Invalid build path or variable: ", value));
		return File::ResolveIncludePath(folder, expanded);
	};
	auto measure = [&](Data::PropertySet & target, Key32 component)
	{
		UInt64 total = 0;
		for (auto & file : Data::GetPropertySetArray(platform, "files"))
		{
			if (Data::GetKey32(file, "component") == component) total += MeasureSize(expand_build_path(Required(file, "src")));
		}
		Data::SetUInt32(target, "size_kb", UInt32(total / 1024));
	};
	if (!output_path_only)
	{
		measure(manifest, {});
		for (auto & component : Data::AcquirePropertySetArray(manifest, "components")->value) measure(component, Data::GetKey32(component, "id"));
	}
	auto cfg_folder = Data::GetCString(platform, "output_folder");
	auto cfg_filename = Data::GetCString(platform, "output_filename");
	auto filename = cfg_filename ? ExpandPath(ConfigPath(cfg_filename), manifest) : WString(Data::GetWString(manifest, "product"));
	WString folder;
	if (auto legacy_output = Data::GetCString(platform, "output"); legacy_output && !cfg_folder && !cfg_filename)
	{
		auto legacy_path = expand_build_path(legacy_output);
		auto [legacy_folder, legacy_filename] = File::SplitFilename(legacy_path);
		folder = legacy_folder;
		filename = legacy_filename;
	}
	if (auto output_folder = Data::GetCString(args, "output-folder")) folder = Path(cwd, output_folder);
	else if (!folder) folder = expand_build_path(cfg_folder ? cfg_folder : CString::View("output/"));
	Require(IsPathComponent(filename) && !Search(filename, L':'), "output_filename must be a filename without a directory");
	auto output = Join(File::CorrectTrailingStroke(folder), platform_name == "linux" ? filename : File::SetExtension(filename, platform_name == "windows" ? L"exe" : L"app"));
	if (output_path_only)
	{
		File::WriteLine(out, output);
		return;
	}
	const bool windows = platform_name == "windows";
	const bool macos = platform_name == "macos";
	auto embed_script = [&](Data::PropertySet & target, Key32 key, CString::View source)
	{
		auto script = Data::DecodeUTF8(ReadFileBytes(expand_build_path(source)));
		if (script && script.GetFirst() == 0xfeff) script.Remove(0);
		Require(bool(script) && !Search(script, L'\0'), Join("Invalid script ", source));
		if (!windows) script = Replace(script, L"\r\n", L"\n");
		Data::SetWString(target, key, script);
	};

	auto cfg_locations = Data::GetPropertySetArray(platform, "locations");
	auto manifest_locations = Data::AcquirePropertySetArray(manifest, "locations");
	for (UInt i = 0; i < cfg_locations.size; ++i)
	{
		for (auto key : { CString::View("detect"), CString::View("check") })
		{
			auto source = Data::GetCString(cfg_locations[i], Key32(key));
			if (!source) continue;
			embed_script(*manifest_locations->value[i], Key32(key), source);
		}
	}

	// Exact paths only, at least two folders deep, so a mistake cannot name a shared folder such as Program Files.
	Array<WString> remove;
	for (auto & entry : Data::GetCStringArray(platform, "remove"))
	{
		auto target = ConfigPath(entry);
		auto expanded = ExpandPath(target, manifest);
		Require(System::IsAbsolutePath(expanded) && !Search(target, L'*') && !Search(target, L'?') && expanded.GetLast() != L'/', Join("remove needs exact paths: ", entry));
		auto parts = Split(Mid(ToView(expanded), windows ? 0 : 1), L'/');
		// macOS keeps shared folders deeper (/Library/Audio/Plug-Ins), but apps sit one level down.
		const UInt depth = macos ? (File::GetExtension(expanded) ? 2 : 4) : windows ? 4 : 3;
		Require(parts.GetSize() >= depth, Join("Refusing to remove a top-level folder: ", entry));
		auto plugins = Platform::GetSystemLocation(L"AudioPlugIns");
		Require(!plugins || !Search(expanded, plugins) || File::GetExtension(expanded), Join("Refusing to remove a shared plug-in folder: ", entry));
		for (auto part : parts) Require(IsPathComponent(part), Join("Invalid path in remove: ", entry));
		for (auto & location : Data::GetPropertySetArray(manifest, "locations"))
		{
			auto folder = Join(ExpandPath(Data::GetWString(location, "path"), manifest), L"/");
			auto removed = Join(expanded, L"/");
			Require(!macos || folder.GetSize() < removed.GetSize() || Left(folder, removed.GetSize()) != removed, Join("Refusing to remove a folder this product installs into: ", entry));
		}
		remove.Push(target);
	}
	Data::SetWStringArray(manifest, "remove", remove);
	Data::SetBool(manifest, "remove_previous", Data::GetBool(platform, "remove_previous"));

	auto custom = Data::GetPropertySetArray(platform, "custom");
	if (custom)
	{
		auto actions = Data::AcquirePropertySetArray(manifest, "custom");
		auto keymap = Data::GetKeyMap(cfg);
		Array<Key32> ids;
		for (auto & action : custom)
		{
			auto target = Data::AddPropertySet(actions);
			SetIdentity(target, action, keymap, ids);
			if (auto components = Data::GetKey32Array(action, "components")) Data::SetKey32Array(target, "components", components);
			Data::SetBool(target, "automatic", Data::GetBool(action, "automatic"));
			Data::SetBool(target, "default", Data::GetBool(action, "default"));
			Data::SetBool(target, "elevated", Data::GetBool(action, "elevated", platform_name == "windows"));
			Data::SetBool(target, "required", Data::GetBool(action, "required", true));
			Require(platform_name != "linux" || !Data::GetBool(action, "elevated"), "Linux installers run without administrator rights");
			embed_script(target, "install", Required(action, "install"));
			if (auto source = Data::GetCString(action, "uninstall"))
			{
				embed_script(target, "uninstall", source);
			}
		}
	}
	Platform::Pack(manifest, cfg, *platform, args, expand_build_path, output, out);
}
