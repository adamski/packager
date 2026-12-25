#include "linux.h"

#include <dlfcn.h>
#include <gnu/libc-version.h>
#include <unistd.h>

REFLEX_USE(Reflex);

REFLEX_BEGIN_INTERNAL(Installer)

// Package names for the libraries Reflex apps and plug-ins link. dnf and zypper find packages by library name, so they
// need no table. Where a distribution renamed a package, the newer name comes first.
struct SystemLibrary
{
	const char * library;
	const char * apt;
	const char * pacman;
};

constexpr SystemLibrary kSystemLibraries[] =
{
	{ "libasound.so.2", "libasound2t64 libasound2", "alsa-lib" },
	{ "libcurl.so.4", "libcurl4t64 libcurl4", "curl" },
	{ "libdbus-1.so.3", "libdbus-1-3", "dbus" },
	{ "libEGL.so.1", "libegl1", "libglvnd" },
	{ "libGLESv2.so.2", "libgles2", "libglvnd" },
	{ "libX11.so.6", "libx11-6", "libx11" },
	{ "libX11-xcb.so.1", "libx11-xcb1", "libx11" },
	{ "libxcb.so.1", "libxcb1", "libxcb" },
	{ "libxcb-cursor.so.0", "libxcb-cursor0", "xcb-util-cursor" },
	{ "libxcb-icccm.so.4", "libxcb-icccm4", "xcb-util-wm" },
	{ "libxcb-randr.so.0", "libxcb-randr0", "libxcb" },
	{ "libxcb-sync.so.1", "libxcb-sync1", "libxcb" },
	{ "libxcb-xkb.so.1", "libxcb-xkb1", "libxcb" },
	{ "libxkbcommon.so.0", "libxkbcommon0", "libxkbcommon" },
	{ "libxkbcommon-x11.so.0", "libxkbcommon-x11-0", "libxkbcommon-x11" },
};

const SystemLibrary * FindLibrary(const std::string & name)
{
	for (auto & entry : kSystemLibraries) if (name == entry.library) return &entry;
	return nullptr;
}

bool HasTool(const char * name)
{
	for (auto folder : { "/usr/bin/", "/bin/", "/usr/sbin/" }) if (!access((std::string(folder) + name).c_str(), X_OK)) return true;
	return false;
}

// The first of several names that this release of the distribution can install.
std::string AptPackage(std::string names)
{
	while (true)
	{
		const auto space = names.find(' ');
		const auto name = names.substr(0, space);
		if (space == std::string::npos) return name;
		std::string details;
		if (!Linux::Run({ "apt-cache", "show", name }, {}, &details, true) && details.find("Package: ") != std::string::npos) return name;
		names = names.substr(space + 1);
	}
}

void Add(std::string & list, const std::string & item)
{
	if ((" " + list + " ").find(" " + item + " ") == std::string::npos) list += (list.empty() ? "" : " ") + item;
}

REFLEX_END_INTERNAL

// Adds an action that installs whatever the payload links and this system does not have. Hosts skip a plug-in with a
// missing library without saying why, so it has to be found here.
void Installer::Platform::PrepareInstall(Install & install)
{
	std::string missing, packages, unknown;
	const bool apt = HasTool("apt-get"), dnf = HasTool("dnf"), zypper = HasTool("zypper"), pacman = HasTool("pacman");
	for (auto & library : Data::GetWStringArray(install.package, "requires"))
	{
		const auto name = Linux::ToUTF8(library);
		if (dlopen(name.c_str(), RTLD_LAZY | RTLD_LOCAL)) continue;
		Add(missing, name);
		auto entry = FindLibrary(name);
		if (dnf || zypper) Add(packages, "'" + name + "()(64bit)'");
		else if (apt && entry) Add(packages, AptPackage(entry->apt));
		else if (pacman && entry) Add(packages, entry->pacman);
		else Add(unknown, name);
	}

	auto required = Linux::ToUTF8(Data::GetWString(install.package, "glibc"));
	if (!required.empty() && strverscmp(required.c_str(), gnu_get_libc_version()) > 0)
	{
		install.system_warning.Append(Linux::FromUTF8("This needs a newer version of Linux and will not start on this one: it needs glibc "
			+ required + ", and this system has " + gnu_get_libc_version() + "."));
		return;
	}
	if (missing.empty()) return;

	install.system_warning.Append(Linux::FromUTF8("Not installed on this system, and needed: " + missing + "."));
	if (!unknown.empty()) install.system_warning.Append(Linux::FromUTF8(" Install the packages that provide " + unknown + " with your software manager."));
	if (packages.empty()) return;

	const std::string tool = apt && !dnf && !zypper ? "apt-get" : dnf ? "dnf" : zypper ? "zypper" : "pacman";
	const std::string command = tool == "pacman" ? "pacman -S --needed --noconfirm " + packages
		: tool == "zypper" ? "zypper --non-interactive install " + packages : tool + " install -y " + packages;
	const std::string manual = "sudo " + (tool == "apt-get" ? "apt install " + packages : tool == "pacman" ? "pacman -S " + packages : tool + " install " + packages);
	// A package list that was never fetched, or is out of date, is the usual reason for apt to fail.
	const std::string root = tool == "apt-get" ? "export DEBIAN_FRONTEND=noninteractive; " + command + " || { apt-get update && " + command + "; }" : command;
	const std::string script = "command=$(cat <<'END'\n" + root + "\nEND\n)\n"
		"if [ \"$(id -u)\" = 0 ]; then sh -c \"$command\"; else pkexec sh -c \"$command\" 2>/dev/null; fi >/dev/null && exit 0\n"
		"cat <<'END'\nIt will not start without them. Run this in a terminal:\n" + manual + "\nEND\nexit 1\n";
	install.system_warning.Append(Linux::FromUTF8(" Setup can install them now, which asks for your password. To do it yourself, run: " + manual));

	auto action = Data::AddPropertySet(Data::AcquirePropertySetArray(install.package, "custom"));
	Data::SetKey32(action, "id", K32("SystemLibraries"));
	Data::SetWString(action, "name", L"SystemLibraries");
	Data::SetWString(action, "desc", L"Install missing system libraries");
	Data::SetBool(action, "default", true);
	Data::SetBool(action, "required", false);
	Data::SetWString(action, "install", Linux::FromUTF8(script));
}
