#include "macos.h"
#include "../locations.h"

#include <filesystem>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

REFLEX_USE(Reflex);

namespace fs = std::filesystem;

REFLEX_BEGIN_INTERNAL(Installer)

constexpr UInt32 kMacInstallFailed = 1;
constexpr UInt32 kNeedsRoot = 2;
constexpr Int32 kReceiptVersion = 1;

// Arguments: root|user, a new private folder, then operations. Each phase walks the whole list, so everything is
// unpacked and every destination checked before anything is removed.
//   before|script <name> <required> <count> <NAME=value>... <script>
//   file <archive or bundle> <folder> <name> <merge|replace>
//   remove <path>
//   clear <path>			as remove, but leaves what is behind a link that enter refuses
//   write <path> <hex>
//   prune <folder>
constexpr WString::View kSetup = LR"SETUP(
set -efu
unset CDPATH
umask 022
role=$1 work=$2
shift 2
item= notes= left=0 staged=0
/bin/mkdir -m 755 "$work"
finish() {
    status=$?
    cd /
    i=0
    while [ "$i" -lt "$staged" ]; do
        i=$((i + 1))
        eval "folder=\$stage_$i"
        present "$folder/backup" || /bin/rm -rf "$folder"
    done
    /bin/rm -f "$work/progress"
    /bin/rmdir "$work" 2>/dev/null
    if [ "$left" -gt 5 ]; then notes="${notes}and $((left - 5)) more
"; fi
    if [ "$status" -ne 0 ]; then echo "$item" >&2; else printf '%s' "$notes"; fi
}
present() { [ -e "$1" ] || [ -L "$1" ]; }
trap finish EXIT
# Ignores case, as most Mac disks do: CLAP also opens a folder named Clap.
at() {
    actual=$(/bin/pwd -P)
    [ "$actual" = "$1" ] || printf '%s\n' "$actual" | LC_ALL=C /usr/bin/grep -Fixq -- "$1"
}
tick() { printf . >> "$work/progress"; }

# Goes to a folder. As root, only follows a link nobody but root can have made or can replace.
# Returns 1 for a missing folder, and 2 for a refused link if told to skip those. Every other failure exits, because set -e is off when a caller tests the result.
enter() {
    remaining=${1#/}
    cd / || exit 1
    here=
    while [ -n "$remaining" ]; do
        part=${remaining%%/*}
        if [ "$part" = "$remaining" ]; then remaining=; else remaining=${remaining#*/}; fi
        [ -n "$part" ] || continue
        if [ ! -d "./$part" ]; then
            [ "$2" = create ] || return 1
            /bin/mkdir "./$part" || exit 1
        fi
        trusted=no
        if [ "$role" = user ]; then trusted=yes
        elif [ -L "./$part" ] && [ "$(/usr/bin/stat -f %u "./$part")" = 0 ]; then
            case $(/usr/bin/stat -f '%u %Sp' .) in "0 d"????-??-*) trusted=yes ;; esac
        fi
        cd -P "./$part" || exit 1
        if [ "$trusted" = no ] && ! at "$here/$part"; then
            [ "$2" != skip ] || return 2
            echo "This is a link that other accounts can change, so Setup can't use it. Replace it with a folder, or install without this component:" >&2
            echo "$here/$part" >&2
            exit 1
        fi
        here=$(/bin/pwd -P) || exit 1
        [ "$here" != / ] || here=
    done
}
publish() {
    if present "$2"; then /bin/mv -fh "$2" "$stage/backup"; fi
    if /bin/mv -fh "$1" "$2"; then
        /bin/rm -rf "$stage/backup"
    else
        if present "$stage/backup" && ! /bin/mv -fh "$stage/backup" "$2"; then
            echo "Previous item saved in $stage/backup" >&2
        fi
        return 1
    fi
}
merge() (
    # Recurse only into actual destination directories. Incoming links are leaves.
    set +f
    for source in "$1"/* "$1"/.[!.]* "$1"/..?*; do
        present "$source" || continue
        name=${source##*/}
        if [ -d "$source" ] && [ ! -L "$source" ] && [ -d "./$name" ] && [ ! -L "./$name" ]; then
            (cd -P "./$name"; at "$2/$name"; merge "$source" "$2/$name")
        else
            publish "$source" "./$name"
        fi
    done
)
stage_file() {
    enter "$2" create
    stage="$work/$index"
    # A rename is only atomic within a volume, so unpack on the destination's.
    if [ "$(/usr/bin/stat -f %d .)" != "$(/usr/bin/stat -f %d "$work")" ]; then stage="$here/${work##*/}.$index"; fi
    # Private, because unpacked files belong to the archive's owner until chown runs.
    /bin/mkdir -m 700 "$stage"
    eval "stage_$index=\$stage"
    staged=$index
    if [ -d "$1" ]; then
        /usr/bin/ditto --noqtn --noacl "$1" "$stage/payload/$3"
    elif [ "${1##*.}" = txz ]; then
        /bin/mkdir "$stage/payload"
        # From stdin, because tar copies the quarantine flag of an archive it opens itself.
        /usr/bin/tar -xpf - -C "$stage/payload" "./$3" < "$1"
    else
        /usr/bin/ditto -x -k --noqtn --noacl "$1" "$stage/payload"
    fi
    [ -e "$stage/payload/$3" ] && [ ! -L "$stage/payload/$3" ]
    # Archives keep the owner from the computer that made them.
    [ "$role" = user ] || /usr/sbin/chown -hR root:wheel "$stage/payload"
    tick
}
publish_file() {
    enter "$2" create
    eval "stage=\$stage_$index"
    if [ "$4" = merge ] && [ -d "./$3" ] && [ ! -L "./$3" ]; then
        (cd -P "./$3"; at "$here/$3"; merge "$stage/payload/$3" "$here/$3")
    else
        publish "$stage/payload/$3" "./$3"
    fi
    /bin/rm -rf "$stage"
    tick
}
remove() {
    if enter "${1%/*}" existing && present "./${1##*/}"; then /bin/rm -rf "./${1##*/}"; fi
}
# Uninstall goes on without a file it can't remove, such as one in Documents when the user refuses access.
discard() {
    if (remove "$1") 2>/dev/null; then return 0; fi
    left=$((left + 1))
    if [ "$left" = 1 ]; then notes="${notes}Some files could not be removed. You can delete them in Finder:
"; fi
    if [ "$left" -le 5 ]; then notes="$notes$1
"; fi
}
# macOS refuses access to Documents when the app that asks is no longer on disk, so the running uninstaller is only moved. macOS clears this folder.
park() {
    if enter "${1%/*}" existing && present "./${1##*/}"; then
        kept=$(/usr/bin/mktemp -d /private/tmp/.reflex-setup.XXXXXXXX) && /bin/chmod 755 "$kept" && /bin/mv "./${1##*/}" "$kept/" || /bin/rm -rf "./${1##*/}"
    fi
}
clear() {
    if enter "${1%/*}" skip; then remove "$1"
    elif [ $? = 2 ] && present "$1"; then
        notes="${notes}The previous version is still here, because its folder is a link that Setup can't use:
$1

"
    fi
}
write() {
    enter "${1%/*}" create
    printf '%s' "$2" | /usr/bin/xxd -r -p > "./${1##*/}.new"
    /bin/mv -f "./${1##*/}.new" "./${1##*/}"
}
run_script() {
    name=$1 required=$2 count=$3
    shift 3
    # Move the variables behind the operations that follow this one, then drop those.
    following=$(($# - count))
    i=0
    while [ "$i" -lt "$count" ]; do set -- "$@" "$1"; shift; i=$((i + 1)); done
    body=$1
    shift "$following"
    cd /
    if output=$(/usr/bin/env "$@" /bin/sh -c "$body" "$name" 2>&1); then return 0; fi
    if [ "$required" = yes ]; then
        printf '%s\n' "$output" >&2
        exit 1
    fi
    notes="$notes$name: not done
$output

"
}
for phase in before stage remove write publish prune script; do
    index=0
    each() {
        while [ "$#" -gt 0 ]; do
            op=$1
            shift
            case $op in
                before|script) item=$1; size=$((4 + $3)) ;;
                file) item="$2/$3"; size=4; index=$((index + 1)) ;;
                write) item=$1; size=2 ;;
                remove|discard|park|clear|prune) item=$1; size=1 ;;
                *) exit 1 ;;
            esac
            case $phase.$op in
                before.before|script.script) run_script "$@" ;;
                stage.file) stage_file "$@" ;;
                stage.write) enter "${1%/*}" existing || : ;;
                publish.file) publish_file "$@" ;;
                remove.remove) remove "$1" ;;
                remove.discard) discard "$1" ;;
                remove.park) park "$1" ;;
                remove.clear) clear "$1" ;;
                write.write) write "$1" "$2" ;;
                prune.prune) /bin/rmdir "$1" 2>/dev/null || : ;;
            esac
            shift "$size"
        done
    }
    each "$@"
done
exit 0
)SETUP";

struct Plan
{
	Array<WString> operations;
	Array<WString> files;		// for the receipt
	Array<WString> folders;
	Array<WString> scripts;
	Array<ConstReference<Data::PropertySet>> actions;
	UInt count = 0;
};

fs::path ToPath(WString::View path)
{
	auto bytes = Data::EncodeUTF8(path);
	return std::string(reinterpret_cast<const char *>(bytes.GetData()), bytes.GetSize());
}

WString FromPath(const fs::path & path)
{
	auto & text = path.native();
	return Data::DecodeUTF8(Data::Archive::View(reinterpret_cast<const UInt8 *>(text.data()), UInt(text.size())));
}

bool IsWithin(WString::View path, WString::View root)
{
	return path == root || (path.size > root.size && Left(path, root.size) == root && path[root.size] == L'/');
}

// A folder the user can't write to needs the administrator step too.
bool IsSystemPath(WString::View path)
{
	for (auto id : { L"ProgramFiles", L"AppData", L"AudioPlugIns" })
	{
		if (IsWithin(path, Platform::GetSystemLocation(id))) return true;
	}
	if (IsWithin(path, Platform::GetSystemLocation(L"Home"))) return false;
	std::error_code ignored;
	auto folder = ToPath(path);
	while (folder.has_relative_path() && !fs::exists(folder, ignored)) folder = folder.parent_path();
	return access(folder.c_str(), W_OK) != 0;
}

WString StateFolder(const Data::PropertySet & package, bool system)
{
	auto base = system ? Platform::GetSystemLocation(L"AppData") : Join(Platform::GetSystemLocation(L"Home"), L"/Library/Application Support");
	return Join(base, L"/", Data::GetWString(package, "vendor"), L"/Installer/", GetUTF8String(package, "app_id"));
}

WString ReceiptPath(const Data::PropertySet & package, bool system)
{
	return Join(StateFolder(package, system), L"/files.dat");
}

// In a folder people look in, because macOS has no list of installed programs.
WString UninstallerFolder(bool system)
{
	return system ? Join(Platform::GetSystemLocation(L"ProgramFiles"), L"/Utilities") : Join(Platform::GetSystemLocation(L"Home"), L"/Applications");
}

WString UninstallerName(const Data::PropertySet & package)
{
	return Join(L"Uninstall ", Data::GetWString(package, "product"), L".app");
}

bool ReadReceipt(const WString & path, Data::PropertySet & receipt)
{
	auto bytes = File::Open(path);
	return bytes && Data::kPropertySetFormat->Decode(bytes, receipt) && Data::GetInt32(receipt, "format") == kReceiptVersion;
}

void Record(Array<WString> & paths, const WString & path)
{
	if (!Search(paths, path)) paths.Push(path);
}

void RecordFolders(Array<WString> & folders, WString::View path)
{
	std::error_code ignored;
	for (auto folder = ToPath(path); folder.has_relative_path() && !fs::exists(folder, ignored); folder = folder.parent_path()) Record(folders, FromPath(folder));
}

void AddScript(Array<WString> & operations, WString::View operation, WString::View name, bool required, ArrayView<WString> environment, WString::View script)
{
	operations.Push(operation);
	operations.Push(name);
	operations.Push(required ? L"yes" : L"no");
	operations.Push(ToWString(environment.size));
	operations.Append(environment);
	operations.Push(script);
}

void AddPrunes(Plan & plan)
{
	Sort(plan.folders, [](const WString & a, const WString & b) { return a.GetSize() > b.GetSize(); });
	for (auto & folder : plan.folders)
	{
		plan.operations.Push(L"prune");
		plan.operations.Push(folder);
	}
}

UInt32 RunPlan(const Data::PropertySet & package, bool system, bool silent, const Plan & plan, const Function<void(UInt)> & progress, WString & notes, WString & problem)
{
	UInt8 random[8];
	if (!System::GenerateRandomBytes({ random, 8 })) return kMacInstallFailed;
	auto id = ToWString(Data::BytesToHex({ random, 8 }));
	// Root's folder sits beside its destinations, where no other account can create or replace it.
	auto work = Join(system ? L"/Library/" : L"/private/tmp/", L".reflex-setup.", id);

	Array<WString> args = { L"-c", kSetup, L"reflex-setup", system ? L"root" : L"user", work };
	args.Append(plan.operations);

	auto poll = [&]()
	{
		Tuple<UInt64, UInt64> attributes;
		if (progress && System::GetFileAttributes(Join(work, L"/progress"), attributes)) progress(UInt(attributes.a));
	};
	WString output;
	Int32 status;
	if (!system) status = Platform::RunAsUser(L"/bin/sh", args, &output, &problem, poll);
	else if (geteuid() == 0) status = Platform::Run(L"/bin/sh", args, &output, &problem, poll);
	else if (silent)
	{
		problem.Clear();
		return kNeedsRoot;
	}
	else
	{
		// A second copy of this app asks, so the prompt has its name. The wizard stays in the user session.
		Array<WString> authorized = { Platform::kAuthorize, Join(Data::GetWString(package, "product"), L" Setup needs to change files that all users of this Mac share.") };
		authorized.Append(args);
		status = Platform::Run(System::GetExecutablePath(), authorized, &output, &problem, poll);
		if (status == Platform::kAuthorizeCancelled) return kNotApproved;
	}
	if (status)
	{
		if (!system && Search(problem, L"Operation not permitted")) problem.Append(L"\nIf macOS asked for access to this folder, allow it in System Settings > Privacy & Security > Files & Folders, then try again.");
		return kMacInstallFailed;
	}
	problem.Clear();
	notes.Append(output);
	return 0;
}

// Compares versions such as 1.0.10 and 1.0.9 by number.
bool IsNewer(WString::View a, WString::View b)
{
	auto x = Split(a, L'.');
	auto y = Split(b, L'.');
	for (UInt i = 0; i < x.GetSize() || i < y.GetSize(); ++i)
	{
		auto p = i < x.GetSize() ? ToUInt32(x[i]) : 0;
		auto q = i < y.GetSize() ? ToUInt32(y[i]) : 0;
		if (p != q) return p > q;
	}
	return false;
}

REFLEX_END_INTERNAL

Reflex::UInt32 Installer::Platform::InstallFiles(Install & install, Function<void(Float32)> progress, WString & problem)
{
	const auto & package = install.package;
	Plan plans[2];		// user, system
	bool refresh_au = false;
	const bool first_attempt = !install.cleaned;

	if (first_attempt)
	{
		for (bool system : { false, true })
		{
			auto path = ReceiptPath(package, system);
			if (!File::Exists(path)) continue;
			problem = path;
			Data::PropertySet receipt;
			if (!ReadReceipt(path, receipt)) return kInvalidData;
			for (auto & folder : Data::GetWStringArray(receipt, "folders")) Record(install.folders, folder);
			auto & list = Data::GetBool(package, "remove_previous") ? install.obsolete : install.installed;
			for (auto & file : Data::GetWStringArray(receipt, "files"))
			{
				// The user can edit their own receipt, so it can't name files that need an administrator.
				if (system || !IsSystemPath(file)) Record(list, file);
			}
		}
		for (auto & target : Data::GetWStringArray(package, "remove"))
		{
			if (auto path = ExpandPath(install, target); IsMacDestination(path)) Record(install.obsolete, path);
		}
		// A retry works from this list, as the receipts on disk may already describe the new version.
		install.cleaned = true;
	}
	for (auto & path : install.installed) plans[IsSystemPath(path)].files.Push(path);
	for (auto & path : install.folders) plans[IsSystemPath(path)].folders.Push(path);

	auto add = [&](const WString & source, const WString & folder, const WString & name, bool merge) -> Plan &
	{
		auto & plan = plans[IsSystemPath(folder)];
		RecordFolders(plan.folders, folder);
		for (WString::View value : { WString::View(L"file"), ToView(source), ToView(folder), ToView(name), WString::View(merge ? L"merge" : L"replace") }) plan.operations.Push(value);
		++plan.count;
		return plan;
	};

	for (auto & file : Data::GetPropertySetArray(package, "files"))
	{
		if (!IsSelected(install, file)) continue;
		auto folder = ExpandPath(install, Data::GetWString(file, "destination"));
		File::RemoveTrailingStroke(folder);
		WString name = Data::GetWString(file, "relative_path");
		auto id = Data::GetUInt32(file, "resource");
		auto archive = Join(ResourceFolder(), ToWString(id), Data::GetBool(file, "solid") ? L".txz" : L".zip");
		auto target = Join(folder, L"/", name);
		problem = target;
		if (!IsMacDestination(folder) || !IsPathComponent(name) || id < kFirstPayload || id > 65535 || !File::Exists(archive)) return kInvalidData;
		if (auto version = Data::GetWString(file, "bundle_version"))
		{
			WString installed;
			if (Run(L"/usr/libexec/PlistBuddy", { L"-c", L"Print :CFBundleVersion", Join(target, L"/Contents/Info.plist") }, &installed) == 0 && IsNewer(Trim(ToView(installed)), version))
			{
				if (auto idx = Search(install.obsolete, target)) install.obsolete.Remove(idx.value);
				if (!Data::GetBool(file, "keep")) Record(plans[IsSystemPath(folder)].files, target);
				continue;
			}
		}
		const bool merge = Data::GetBool(file, "merge");
		auto & plan = add(archive, folder, name, merge);
		refresh_au |= folder == L"/Library/Audio/Plug-Ins/Components";
		if (Data::GetBool(file, "keep")) continue;
		if (!merge) Record(plan.files, target);
		else
		{
			for (auto & path : Data::GetWStringArray(file, "contents"))
			{
				auto item = Join(target, L"/", path);
				Record(plan.files, item);
				RecordFolders(plan.folders, File::RemoveTrailingStroke(File::SplitFilename(item).a));
			}
		}
	}

	for (auto & path : install.obsolete)
	{
		auto & operations = plans[IsSystemPath(path)].operations;
		operations.Push(L"clear");
		operations.Push(path);
	}

	bool shared = bool(plans[true].operations);
	for (auto & action : Data::GetPropertySetArray(package, "custom")) shared |= Data::GetBool(action, "elevated") && ShouldRunAction(install, action);
	auto uninstaller_folder = UninstallerFolder(shared);
	auto uninstaller = Join(uninstaller_folder, L"/", UninstallerName(package));
	auto environment = ScriptEnvironment(install);
	environment.Push(Join(L"INSTALL_UNINSTALLER=", uninstaller));
	for (auto & action : Data::GetPropertySetArray(package, "custom"))
	{
		if (!ShouldRunAction(install, action)) continue;
		auto & plan = plans[Data::GetBool(action, "elevated")];
		AddScript(plan.scripts, L"script", Data::GetWString(action, "desc"), Data::GetBool(action, "required", true), environment, Data::GetWString(action, "install"));
		if (Data::GetWString(action, "uninstall")) plan.actions.Push(action);
	}

	problem = File::ResolveIncludePath(ResourceFolder(), Join(L"../../Helpers/", UninstallerName(package)));
	if (!File::Exists(problem)) return kInvalidData;
	Record(add(problem, uninstaller_folder, UninstallerName(package), false).files, uninstaller);

	for (bool is_system : { false, true })
	{
		auto & plan = plans[is_system];
		auto path = ReceiptPath(package, is_system);
		if (plan.files || plan.actions)
		{
			RecordFolders(plan.folders, StateFolder(package, is_system));
			Data::PropertySet receipt;
			Data::SetInt32(receipt, "format", kReceiptVersion);
			Data::SetWString(receipt, "version", Data::GetWString(package, "version"));
			Data::SetWStringArray(receipt, "files", plan.files);
			Data::SetWStringArray(receipt, "folders", plan.folders);
			auto actions = Data::AcquirePropertySetArray(receipt, "custom");
			for (auto & action : plan.actions)
			{
				auto saved = Data::AddPropertySet(actions);
				Data::SetWString(saved, "desc", Data::GetWString(action, "desc"));
				Data::SetWString(saved, "uninstall", Data::GetWString(action, "uninstall"));
				Data::SetBool(saved, "required", Data::GetBool(action, "required", true));
				Data::SetWStringArray(saved, "environment", environment);
			}
			// Written before the files, so an installation that stops part-way can still be removed.
			plan.operations.Push(L"write");
			plan.operations.Push(path);
			plan.operations.Push(ToWString(Data::BytesToHex(Data::EncodePropertySet(Data::kPropertySetFormat, receipt))));
		}
		else if (File::Exists(path))
		{
			plan.operations.Push(L"remove");
			plan.operations.Push(path);
		}
		AddPrunes(plan);
		plan.operations.Append(plan.scripts);
	}

	// Each file counts twice: unpacked, then published.
	const auto total = Float32(2 * (plans[0].count + plans[1].count));
	install.notes.Clear();
	UInt done = 0;
	for (bool is_system : { true, false })
	{
		auto & plan = plans[is_system];
		if (!plan.operations) continue;
		auto report = [&](UInt count) { progress(Float32(done + count) / total); };
		if (auto error = RunPlan(package, is_system, install.silent, plan, report, install.notes, problem))
		{
			if (error != kNotApproved) return error;
			if (!first_attempt)
			{
				problem = L"Administrator approval was cancelled.";
				return kMacInstallFailed;
			}
			// The system part runs first, so the disk is untouched and the choices can still change.
			install.cleaned = false;
			install.obsolete.Clear();
			install.installed.Clear();
			install.folders.Clear();
			return error;
		}
		done += 2 * plan.count;
	}
	if (refresh_au) RunAsUser(L"/usr/bin/killall", { L"AudioComponentRegistrar" });
	problem.Clear();
	progress(1);
	return 0;
}

Reflex::UInt32 Installer::Platform::UninstallFiles(Install & install, WString & problem)
{
	const auto & package = install.package;
	bool found = false;
	// The system part first, so cancelling the password prompt changes nothing.
	for (bool system : { true, false })
	{
		auto path = ReceiptPath(package, system);
		if (!File::Exists(path)) continue;
		found = true;
		problem = path;
		Data::PropertySet receipt;
		if (!ReadReceipt(path, receipt)) return kInvalidData;
		Plan plan;
		auto actions = Data::GetPropertySetArray(receipt, "custom");
		for (UInt i = actions.size; i; --i)
		{
			auto & action = actions[i - 1];
			AddScript(plan.operations, L"before", Data::GetWString(action, "desc"), Data::GetBool(action, "required", true), Data::GetWStringArray(action, "environment"), Data::GetWString(action, "uninstall"));
		}
		const auto uninstaller = Join(UninstallerFolder(system), L"/", UninstallerName(package));
		const auto files = Data::GetWStringArray(receipt, "files");
		for (auto & file : files)
		{
			if (file == uninstaller) continue;
			plan.operations.Push(system ? L"remove" : L"discard");
			plan.operations.Push(file);
		}
		if (Search(files, uninstaller))
		{
			plan.operations.Push(!system || File::Exists(ReceiptPath(package, false)) ? L"park" : L"remove");
			plan.operations.Push(uninstaller);
		}
		plan.operations.Push(L"remove");
		plan.operations.Push(path);
		plan.folders = Data::GetWStringArray(receipt, "folders");
		Record(plan.folders, StateFolder(package, system));
		AddPrunes(plan);
		if (auto error = RunPlan(package, system, install.silent, plan, {}, install.notes, problem)) return error;
	}
	if (!found)
	{
		problem = ReceiptPath(package, true);
		return kInvalidData;
	}
	return 0;
}

bool Installer::Platform::DetectLocation(const Install & install, const Data::PropertySet & location, WString & path)
{
	auto args = ScriptEnvironment(install);
	for (WString::View arg : { WString::View(L"/bin/sh"), WString::View(L"-c"), Data::GetWString(location, "detect"), WString::View(L"detect") }) args.Push(arg);
	WString output;
	if (RunAsUser(L"/usr/bin/env", args, &output)) return false;
	path = Trim(ToView(output));
	return true;
}

Reflex::WString Installer::Platform::CheckLocation(const Install & install, const Data::PropertySet & location)
{
	auto args = ScriptEnvironment(install);
	for (WString::View arg : { WString::View(L"/bin/sh"), WString::View(L"-c"), Data::GetWString(location, "check"), WString::View(L"check") }) args.Push(arg);
	WString output;
	if (RunAsUser(L"/usr/bin/env", args, &output)) return {};
	return Trim(ToView(output));
}

Reflex::WString Installer::Platform::ErrorMessage(UInt32 error)
{
	if (error == kNeedsRoot) return L"A silent installation needs administrator rights. Run it with sudo.";
	return L"macOS could not complete the file installation.";
}

bool Installer::Platform::CanRetryInstall(UInt32 error)
{
	return error == kMacInstallFailed;
}
