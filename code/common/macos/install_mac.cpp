#include "macos.h"
#include "../locations.h"

REFLEX_USE(Reflex);

REFLEX_BEGIN_INTERNAL(Installer)

constexpr UInt32 kMacInstallFailed = 1;

constexpr WString::View kAuthorizeScript = LR"SETUP(
on run argv
	set commandLine to "/usr/bin/env"
	repeat with arg in argv
		set commandLine to commandLine & " " & quoted form of (contents of arg)
	end repeat
	do shell script commandLine with administrator privileges
end run
)SETUP";

// The authorized process runs only this program and receives each pathname as a
// separate, quoted argument. The executable and the wizard stay in the user session.
constexpr WString::View kAuthorize = LR"SETUP(
on run argv
	set prefix to "/bin/sh -c " & quoted form of (item 1 of argv) & " reflex-setup yes"
	repeat with i from 2 to (count argv) by 4
		set commandLine to prefix
		repeat with j from i to (i + 3)
			set commandLine to commandLine & " " & quoted form of (item j of argv)
		end repeat
		try
			do shell script commandLine with administrator privileges
		on error messageText number errorNumber
			if errorNumber is -128 then error "Administrator approval was cancelled."
			error messageText number errorNumber
		end try
		log "REFLEX_INSTALL_ITEM_COMPLETE"
	end repeat
end run
)SETUP";

// The privileged staging directory lives under /Library, outside writable plug-in
// directories. Verify its device before publishing to avoid a cross-volume copy.
constexpr WString::View kPublish = LR"SETUP(
set -efu
unset CDPATH
umask 022
privileged=$1
shift
cleanup() {
    if [ -n "${stage:-}" ] && [ ! -e "$stage/backup" ] && [ ! -L "$stage/backup" ]; then
        /bin/rm -rf "$stage"
    fi
}
trap 'status=$?; cleanup; if [ "$status" -ne 0 ]; then echo "Destination: ${dest:-}/${name:-}" >&2; fi' EXIT
navigate() {
    remaining=${1#/}
    cd /
    expected=
    while [ -n "$remaining" ]; do
        part=${remaining%%/*}
        if [ "$part" = "$remaining" ]; then remaining=; else remaining=${remaining#*/}; fi
        [ -n "$part" ] || continue
        expected="$expected/$part"
        [ -d "./$part" ] || /bin/mkdir "./$part"
        cd -P "./$part"
        if [ "$privileged" = yes ] && [ "$(/bin/pwd -P)" != "$expected" ]; then
            echo "A system destination contains a symbolic link: $expected" >&2
            exit 1
        fi
    done
}
publish() {
    if [ -e "$2" ] || [ -L "$2" ]; then
        /bin/mv -fh "$2" "$stage/backup"
    fi
    if /bin/mv -fh "$1" "$2"; then
        /bin/rm -rf "$stage/backup"
    else
        if [ -e "$stage/backup" ] || [ -L "$stage/backup" ]; then
            /bin/mv -fh "$stage/backup" "$2" || echo "Previous item saved in $stage/backup" >&2
        fi
        return 1
    fi
}
merge() (
    # Recurse only into actual destination directories. Incoming links are leaves.
    set +f
    for source in "$1"/* "$1"/.[!.]* "$1"/..?*; do
        [ -e "$source" ] || [ -L "$source" ] || continue
        name=${source##*/}
        if [ -d "$source" ] && [ ! -L "$source" ] && [ -d "./$name" ] && [ ! -L "./$name" ]; then
            (cd -P "./$name"; [ "$(/bin/pwd -P)" = "$2/$name" ]; merge "$source" "$2/$name")
        else
            publish "$source" "./$name"
        fi
    done
)
while [ "$#" -gt 0 ]; do
    archive=$1 dest=$2 name=$3 mode=$4
    shift 4
    stage=
    navigate "$dest"
    physical=$(/bin/pwd -P)
    if [ "$privileged" = yes ]; then
        stage=$(/usr/bin/mktemp -d /Library/.reflex-setup.XXXXXXXX)
    else
        stage=$(/usr/bin/mktemp -d "$physical/.reflex-setup.XXXXXXXX")
    fi
    [ "$(/usr/bin/stat -f %d .)" = "$(/usr/bin/stat -f %d "$stage")" ] || {
        echo "The staging folder and destination must be on the same volume." >&2
        exit 1
    }
    /usr/bin/ditto -x -k --noqtn --noacl "$archive" "$stage/payload"
    source="$stage/payload/$name"
    [ -e "$source" ] && [ ! -L "$source" ]
    if [ "$mode" = merge ] && [ -d "./$name" ] && [ ! -L "./$name" ]; then
        (cd -P "./$name"; [ "$(/bin/pwd -P)" = "$physical/$name" ]; merge "$source" "$physical/$name")
    else
        publish "$source" "./$name"
    fi
    cleanup
    stage=
    if [ "$privileged" = no ]; then echo REFLEX_INSTALL_ITEM_COMPLETE >&2; fi
done
exit 0
)SETUP";

bool SystemDestination(WString::View path)
{
	for (auto id : { L"ProgramFiles", L"AppData", L"AudioPlugIns" })
	{
		const auto location = Platform::GetSystemLocation(id);
		WString::View root = location;
		if (path == root || (path.size > root.size && Left(path, root.size) == root && path[root.size] == L'/')) return true;
	}
	return false;
}

REFLEX_END_INTERNAL

Reflex::UInt32 Installer::Platform::InstallFiles(Install & install, Function<void(Float32)> progress, WString & problem)
{
	Array<WString> system = { L"-e", kAuthorize, kPublish };
	Array<WString> user = { L"-c", kPublish, L"reflex-setup", L"no" };
	auto files = Data::GetPropertySetArray(install.package, "files");
	UInt count = 0;
	bool refresh_au = false;
	for (auto & file : files)
	{
		if (!IsSelected(install, file)) continue;
		++count;
		auto dest = ExpandPath(install, Data::GetWString(file, "destination"));
		refresh_au |= Data::GetKey32(file, "component") == K32("AU") && File::RemoveTrailingStroke(ToView(dest)) == L"/Library/Audio/Plug-Ins/Components";
		auto name = Data::GetWString(file, "relative_path");
		auto id = Data::GetUInt32(file, "resource");
		auto archive = Join(ResourceFolder(), ToWString(id), L".zip");
		problem = dest;
		if (!IsMacDestination(dest) || !IsPathComponent(name) || id < kFirstPayload || id > 65535 || !File::Exists(archive)) return kInvalidData;
		auto & args = SystemDestination(dest) ? system : user;
		args.Push(archive);
		args.Push(dest);
		args.Push(name);
		args.Push(Data::GetBool(file, "merge") ? L"merge" : L"replace");
	}

	const auto system_count = (system.GetSize() - 3) / 4;
	auto system_progress = [&](UInt done) { progress(Float32(done) / Float32(count)); };
	auto user_progress = [&](UInt done) { progress(Float32(system_count + done) / Float32(count)); };
	if (system_count && Run(L"/usr/bin/osascript", system, &problem, system_progress)) return kMacInstallFailed;
	if (user.GetSize() > 4 && Run(L"/bin/sh", user, &problem, user_progress)) return kMacInstallFailed;
	if (refresh_au) Run(L"/usr/bin/killall", { L"AudioComponentRegistrar" });
	for (auto & action : Data::GetPropertySetArray(install.package, "custom"))
	{
		if (!ShouldRunAction(install, action)) continue;
		bool elevated = Data::GetBool(action, "elevated");
		Array<WString> args;
		if (elevated) args = { L"-e", kAuthorizeScript };
		args.Append(ScriptEnvironment(install));
		args.Push(L"/bin/sh");
		args.Push(L"-c");
		args.Push(Data::GetWString(action, "install"));
		args.Push(Data::GetWString(action, "name"));
		WString details;
		auto status = Run(elevated ? L"/usr/bin/osascript" : L"/usr/bin/env", args, &details);
		if (status)
		{
			problem = Join(Data::GetWString(action, "name"), L" (", ToWString(status), L")\n", details);
			return kScriptFailed;
		}
	}
	problem.Clear();
	progress(1);
	return 0;
}

// The packager refuses detect and check scripts for macOS until these run them.
bool Installer::Platform::DetectLocation(const Install &, const Data::PropertySet &, WString &)
{
	return true;
}

Reflex::WString Installer::Platform::CheckLocation(const Install &, const Data::PropertySet &)
{
	return {};
}

Reflex::WString Installer::Platform::ErrorMessage(UInt32)
{
	return L"macOS could not complete the file installation.";
}

bool Installer::Platform::CanRetryInstall(UInt32 error)
{
	return error == kMacInstallFailed;
}
