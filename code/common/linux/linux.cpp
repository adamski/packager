#include "linux.h"
#include "../locations.h"

#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

REFLEX_USE(Reflex);

extern char ** environ;

std::string Installer::Linux::ToUTF8(WString::View text)
{
	auto bytes = Data::EncodeUTF8(text);
	return std::string(reinterpret_cast<const char *>(bytes.GetData()), bytes.GetSize());
}

Reflex::WString Installer::Linux::FromUTF8(const std::string & text)
{
	return Data::DecodeUTF8(Data::Archive::View(reinterpret_cast<const UInt8 *>(text.data()), UInt(text.size())));
}

std::filesystem::path Installer::Linux::PackagePath()
{
	auto path = std::getenv("REFLEX_SETUP_PACKAGE");
	return path && *path ? std::string(path) : ToUTF8(System::GetExecutablePath());
}

bool Installer::Linux::ReadTrailer(const std::filesystem::path & file, Trailer & trailer)
{
	std::ifstream in(file, std::ios::binary | std::ios::ate);
	const auto size = UInt64(in ? std::streamoff(in.tellg()) : 0);
	if (size < sizeof(Trailer)) return false;
	in.seekg(std::streamoff(size - sizeof(Trailer)));
	in.read(reinterpret_cast<char *>(&trailer), sizeof(Trailer));
	return in && std::memcmp(trailer.magic, kMagic, sizeof(kMagic)) == 0
		&& trailer.wizard_offset < trailer.payload_offset && trailer.payload_size <= size && trailer.metadata_size <= size
		&& trailer.payload_offset + trailer.payload_size + trailer.metadata_size + sizeof(Trailer) == size;
}

int Installer::Linux::Run(const std::vector<std::string> & args, ArrayView<WString> environment, std::string * output, bool errors)
{
	std::vector<std::string> variables;
	for (auto & variable : environment) variables.push_back(ToUTF8(variable));
	for (auto p = environ; *p; ++p)
	{
		if (std::strncmp(*p, "INSTALL_", 8) != 0) variables.push_back(*p);
	}
	std::vector<char *> argv, envp;
	for (auto & arg : args) argv.push_back(const_cast<char *>(arg.c_str()));
	for (auto & variable : variables) envp.push_back(const_cast<char *>(variable.c_str()));
	argv.push_back(nullptr);
	envp.push_back(nullptr);

	// A file, not a pipe: an application that a script starts can keep a pipe open until it closes.
	const int log = output ? memfd_create("output", MFD_CLOEXEC) : -1;
	if (output && log < 0) return -1;
	posix_spawn_file_actions_t actions;
	posix_spawn_file_actions_init(&actions);
	if (output)
	{
		posix_spawn_file_actions_adddup2(&actions, log, 1);
		if (errors) posix_spawn_file_actions_adddup2(&actions, log, 2);
	}
	pid_t pid;
	const auto error = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), envp.data());
	posix_spawn_file_actions_destroy(&actions);
	int status = 0;
	if (!error) while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
	if (output)
	{
		char chunk[4096];
		for (ssize_t count, at = 0; (count = pread(log, chunk, sizeof(chunk), at)) > 0; at += count) output->append(chunk, size_t(count));
		close(log);
	}
	if (error) return -1;
	return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

// Everything is per user, in the folders hosts and desktops search by default.
Reflex::WString Installer::Platform::GetSystemLocation(WString::View id)
{
	auto home = Data::DecodeUTF8(System::GetEnvironmentVariable("HOME"));		// GetPath loses characters outside ASCII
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
		const auto self = Linux::PackagePath();
		Linux::Trailer trailer;
		if (!Linux::ReadTrailer(self, trailer)) return output;
		Data::Archive bytes;
		bytes.SetSize(UInt(trailer.metadata_size));
		std::ifstream in(self, std::ios::binary);
		in.seekg(std::streamoff(trailer.payload_offset + trailer.payload_size));
		in.read(reinterpret_cast<char *>(bytes.GetData()), std::streamsize(bytes.GetSize()));
		if (in) Data::kPropertySetFormat->Decode(bytes, output);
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
