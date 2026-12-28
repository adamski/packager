#include "../package_platform.h"
#include "../../common/linux/linux.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace Reflex;
using namespace Installer::Packaging;
namespace fs = std::filesystem;

const CString::View Installer::Platform::kPackagePlatform = "linux";

// The system libraries and glibc version the payload's programs and plug-ins were linked against.
static std::string AddRequirements(Data::PropertySet & manifest, const std::vector<fs::path> & files)
{
	std::vector<std::string> libraries, provided;
	std::string glibc = "0";
	auto add = [](std::vector<std::string> & list, const std::string & item) { if (std::find(list.begin(), list.end(), item) == list.end()) list.push_back(item); };
	for (auto & file : files)
	{
		char head[4] = {};
		std::ifstream(file, std::ios::binary).read(head, 4);
		if (std::memcmp(head, "\177ELF", 4) != 0) continue;
		provided.push_back(file.filename().string());
		std::string output;
		Require(!Installer::Linux::Run({ "readelf", "-dV", "--wide", file.string() }, {}, &output, false), "readelf failed. Install binutils to package for Linux");
		for (size_t at = 0; (at = output.find("(NEEDED)", at)) != std::string::npos; ++at)
		{
			const auto from = output.find('[', at) + 1;
			const auto name = output.substr(from, output.find(']', from) - from);
			static const char * const kAlways[] = { "libc.so", "libm.so", "libdl.so", "librt.so", "libpthread.so", "ld-linux" };
			bool always = false;
			for (auto prefix : kAlways) always |= name.rfind(prefix, 0) == 0;
			if (!always) add(libraries, name);
		}
		for (size_t at = 0; (at = output.find("Name: GLIBC_", at)) != std::string::npos; ++at)
		{
			const auto from = at + std::strlen("Name: GLIBC_");
			const auto version = output.substr(from, output.find_first_not_of("0123456789.", from) - from);
			if (!version.empty() && strverscmp(version.c_str(), glibc.c_str()) > 0) glibc = version;
		}
	}
	std::sort(libraries.begin(), libraries.end());
	Array<WString> names;
	for (auto & library : libraries) if (std::find(provided.begin(), provided.end(), library) == provided.end()) names.Push(Installer::Linux::FromUTF8(library));
	Data::SetWStringArray(manifest, "requires", names);
	if (glibc != "0") Data::SetWString(manifest, "glibc", Installer::Linux::FromUTF8(glibc));
	return glibc;
}

void Installer::Platform::Pack(Data::PropertySet & manifest, const Data::PropertySet & cfg, const Data::PropertySet & platform, const Data::PropertySet & args,
	const Function<WString(CString::View)> & expand_build_path, const WString & output, System::FileHandle & out)
{
	using Linux::ToUTF8;
	using Linux::FromUTF8;

	auto license = ReadFileBytes(expand_build_path(Required(cfg, "license")));
	auto theme = PackTheme(expand_build_path(Required(cfg, "theme_path")));
	auto template_arg = Data::GetCString(args, "template");
	const fs::path template_path = template_arg ? fs::path(ToUTF8(Path(System::GetCurrentDirectory(), template_arg)))
		: fs::path(ToUTF8(System::GetExecutablePath())).parent_path() / "installer_template";
	Require(fs::is_regular_file(template_path), "The installer template was not found. Build the installer_template target or pass --template");
	const auto launcher_path = template_path.parent_path() / "launcher";
	Require(fs::is_regular_file(launcher_path), "The launcher was not found beside the installer template");
	std::vector<fs::path> payload_files;

	const fs::path target = ToUTF8(output);
	fs::create_directories(target.parent_path());
	auto pattern = (target.parent_path() / ".installer-XXXXXX").string();
	Require(mkdtemp(pattern.data()) != nullptr, "Cannot create a staging folder");
	const fs::path staging = pattern;
	try
	{
		const auto tree = staging / "files";
		fs::create_directory(tree);
		auto payload = Data::AcquirePropertySetArray(manifest, "files");
		UInt resource = 0;
		for (auto & file : Data::GetPropertySetArray(platform, "files"))
		{
			Require(!Data::GetBool(file, "newer_only"), "newer_only is not available on Linux: files there have no version information");
			Require(!Data::GetCStringArray(file, "exclude") && !Data::GetCStringArray(file, "exclude_types"), "exclude and exclude_types are not implemented for Linux");
			auto source = expand_build_path(Required(file, "src"));
			auto destination = ConfigPath(Required(file, "dest"));
			Require(System::IsAbsolutePath(ExpandPath(destination, manifest)), Join("Invalid destination or variable: ", ToCString(destination)));

			auto add = [&](const fs::path & path, const fs::path & relative)
			{
				Require(fs::is_regular_file(path), Join("Not a file: ", ToCString(FromUTF8(path.string()))));
				payload_files.push_back(path);
				auto entry = Data::AddPropertySet(payload);
				Data::SetWString(entry, "destination", destination);
				Data::SetWString(entry, "relative_path", FromUTF8(relative.string()));
				Data::SetKey32(entry, "component", Data::GetKey32(file, "component"));
				Data::SetBool(entry, "keep", Data::GetBool(file, "keep"));
				Data::SetUInt32(entry, "resource", resource);
				fs::create_symlink(fs::absolute(path), tree / std::to_string(resource++));
			};
			const fs::path path = ToUTF8(source);
			if (source.GetLast() == L'/')
			{
				Require(fs::is_directory(path), Join("Expected a directory ", ToCString(source)));
				std::vector<fs::path> found;
				for (auto & entry : fs::recursive_directory_iterator(path)) if (!entry.is_directory()) found.push_back(entry.path());
				std::sort(found.begin(), found.end());
				for (auto & item : found) add(item, item.lexically_relative(path));
			}
			else add(path, path.filename());
		}
		Require(resource != 0, "The installer contains no files");
		AddRequirements(manifest, payload_files);

		// One stream: plug-in formats share most of their code, and xz finds it across files.
		const auto archive = staging / "payload.tar.xz";
		setenv("XZ_OPT", "-9", 1);
		std::string details;
		Require(!Linux::Run({ "tar", "-chJf", archive.string(), "-C", tree.string(), "--hard-dereference", "--sort=name", "--owner=0", "--group=0", "--numeric-owner", "." }, {}, &details, true),
			Join("tar failed: ", ToCString(FromUTF8(details))));

		Data::PropertySet metadata;
		Data::SetBinary(metadata, "manifest", Data::EncodePropertySet(Data::kPropertySetFormat, manifest));
		Data::SetBinary(metadata, "license", license);
		Data::SetBinary(metadata, "theme", theme);
		auto encoded = Data::EncodePropertySet(Data::kPropertySetFormat, metadata);

		// A folder in the archive would only add a step: it holds the installer alone, ready to double-click.
		const auto staged = staging / target.filename();
		const auto wizard_offset = fs::file_size(launcher_path);
		Linux::Trailer trailer = { wizard_offset, wizard_offset + fs::file_size(template_path), fs::file_size(archive), encoded.GetSize(), {}, {} };
		Data::PropertySet ignored;
		AddRequirements(ignored, { template_path }).copy(trailer.glibc, sizeof(trailer.glibc) - 1);
		std::memcpy(trailer.magic, Linux::kMagic, sizeof(trailer.magic));
		{
			std::ofstream file(staged, std::ios::binary);
			file << std::ifstream(launcher_path, std::ios::binary).rdbuf() << std::ifstream(template_path, std::ios::binary).rdbuf() << std::ifstream(archive, std::ios::binary).rdbuf();
			file.write(reinterpret_cast<const char *>(encoded.GetData()), std::streamsize(encoded.GetSize()));
			file.write(reinterpret_cast<const char *>(&trailer), sizeof(trailer));
			file.flush();
			Require(bool(file), "Cannot write the installer");
		}
		Require(!chmod(staged.c_str(), 0755), "Cannot make the installer executable");

		// Browsers drop the execute permission from a bare download. A tar archive keeps it.
		auto download = target;
		download += ".tar.gz";
		Require(!Linux::Run({ "tar", "-czf", download.string(), "-C", staging.string(), "--owner=0", "--group=0", "--numeric-owner", target.filename().string() }, {}, nullptr, false),
			"Cannot create the download archive");
		fs::rename(staged, target);
		File::WriteLine(out, Join(L"Created ", output, L" and its .tar.gz with ", ToWString(resource), L" payload files"));
	}
	catch (...)
	{
		std::error_code ignored;
		fs::remove_all(staging, ignored);
		throw;
	}
	fs::remove_all(staging);
}
