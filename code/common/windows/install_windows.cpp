#include "windows.h"
#include "../locations.h"
#include "reflex_ext/data/hash.h"
#include <Windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <sddl.h>

using namespace Reflex;

REFLEX_BEGIN_INTERNAL(Installer)

constexpr WString::View kUninstallerExe = L"Uninstall.exe";
constexpr WString::View kPipePrefix = L"\\\\.\\pipe\\ReflexSetup-";

UInt32 SendPacket(HANDLE pipe, const Data::PropertySet & packet)
{
	auto bytes = Data::EncodePropertySet(Data::kPropertySetFormat, packet);
	DWORD written;
	if (!WriteFile(pipe, bytes.GetData(), bytes.GetSize(), &written, nullptr)) return GetLastError();
	return written == bytes.GetSize() ? ERROR_SUCCESS : ERROR_WRITE_FAULT;
}

UInt32 ReceivePacket(HANDLE pipe, Data::PropertySet & packet)
{
	Data::Archive bytes;
	DWORD size = 0;
	for (;;)
	{
		constexpr DWORD chunk = 4096;
		bytes.SetSize(size + chunk);
		DWORD received = 0;
		auto ok = ReadFile(pipe, bytes.GetData() + size, chunk, &received, nullptr);
		auto error = ok ? ERROR_SUCCESS : GetLastError();
		size += received;
		if (ok) break;
		if (error != ERROR_MORE_DATA) return error;
		if (size >= 1024 * 1024) return ERROR_BUFFER_OVERFLOW;
	}
	bytes.SetSize(size);
	return Data::kPropertySetFormat->Decode(bytes, packet) ? 0 : kInvalidData;
}

// Only accept the local process created by this invocation of ShellExecuteEx.
UInt32 StartWorker(HANDLE & pipe, WString & problem)
{
	problem = L"Starting the installation worker";
	GUID guid;
	auto hr = CoCreateGuid(&guid);
	if (FAILED(hr)) return UInt32(hr);
	wchar_t id[39];
	StringFromGUID2(guid, id, GetArraySize(id));
	auto channel = WString::View(id, 38);
	auto name = Join(kPipePrefix, channel);
	PSECURITY_DESCRIPTOR descriptor;
	if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
		L"D:P(A;;GA;;;OW)(A;;GA;;;BA)(A;;GA;;;SY)", SDDL_REVISION_1, &descriptor, nullptr)) return GetLastError();
	SECURITY_ATTRIBUTES security = { sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE };
	auto server = CreateNamedPipeW(name.GetData(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
		PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 65536, 65536, 0, &security);
	auto error = server == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
	LocalFree(descriptor);
	if (error) return error;

	auto exe = Replace(System::GetExecutablePath(), L'/', L'\\');
	auto args = Join(L"--setup-worker ", channel, L" --terminate-on-assert");
	SHELLEXECUTEINFOW info{};
	info.cbSize = sizeof(info);
	info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
	info.lpVerb = L"runas";
	info.lpFile = exe.GetData();
	info.lpParameters = args.GetData();
	info.nShow = SW_HIDE;
	problem = L"Administrator approval";
	if (!ShellExecuteExW(&info)) error = GetLastError();
	else if (!info.hProcess) error = ERROR_INVALID_HANDLE;
	else
	{
		problem = L"Connecting to the installation worker";
		// PIPE_NOWAIT lets us notice a worker that exits before opening the pipe.
		while (true)
		{
			if (ConnectNamedPipe(server, nullptr)) continue;
			error = GetLastError();
			if (error == ERROR_PIPE_CONNECTED) { error = ERROR_SUCCESS; break; }
			if (error != ERROR_PIPE_LISTENING) break;
			if (WaitForSingleObject(info.hProcess, 25) != WAIT_TIMEOUT) { error = ERROR_BROKEN_PIPE; break; }
		}
		ULONG pid = 0;
		DWORD mode = PIPE_READMODE_MESSAGE | PIPE_WAIT;
		if (!error && !GetNamedPipeClientProcessId(server, &pid)) error = GetLastError();
		if (!error && pid != GetProcessId(info.hProcess)) error = ERROR_ACCESS_DENIED;
		if (!error && !SetNamedPipeHandleState(server, &mode, nullptr, nullptr)) error = GetLastError();
		CloseHandle(info.hProcess);
	}
	if (error) CloseHandle(server);
	else pipe = server;
	return error;
}

HANDLE ConnectWorker(WString::View channel)
{
	if (channel.size != 38 || channel.GetFirst() != L'{' || !IsUserAnAdmin()) return nullptr;
	GUID guid;
	if (FAILED(CLSIDFromString(WString(channel).GetData(), &guid))) return nullptr;
	auto name = Join(kPipePrefix, channel);
	auto pipe = CreateFileW(name.GetData(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
		SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
	if (pipe == INVALID_HANDLE_VALUE) return nullptr;

	// The server must be another instance of this setup executable.
	ULONG pid;
	auto process = GetNamedPipeServerProcessId(pipe, &pid) ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
	wchar_t image[MAX_PATH];
	DWORD length = MAX_PATH;
	DWORD mode = PIPE_READMODE_MESSAGE | PIPE_WAIT;
	auto exe = Replace(System::GetExecutablePath(), L'/', L'\\');
	bool valid = process && QueryFullProcessImageNameW(process, 0, image, &length)
		&& CompareStringOrdinal(image, int(length), exe.GetData(), int(exe.GetSize()), TRUE) == CSTR_EQUAL
		&& SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);
	if (process) CloseHandle(process);
	if (valid) return pipe;
	CloseHandle(pipe);
	return nullptr;
}

UInt32 RunElevated(HANDLE & pipe, const Data::PropertySet & choices, const Function<void(Float32)> & progress,
	WString & problem, WString & caption, Install * install = nullptr)
{
	if (!pipe)
	{
		if (auto error = StartWorker(pipe, problem)) return error;
	}
	problem = L"Communicating with the installation worker";
	if (auto error = SendPacket(pipe, choices)) return error;
	for (;;)
	{
		Data::PropertySet packet;
		if (auto error = ReceivePacket(pipe, packet)) return error;
		if (auto path = Data::GetWString(packet, "script"))
		{
			WString action = Data::GetWString(packet, "problem");
			auto error = Platform::RunPowerShell(path, Data::GetWStringArray(packet, "environment"), action);
			Data::PropertySet reply;
			Data::SetUInt32(reply, "error", error);
			Data::SetWString(reply, "problem", action);
			if (auto send_error = SendPacket(pipe, reply)) return send_error;
		}
		else if (Data::GetBool(packet, "result"))
		{
			problem = Data::GetWString(packet, "problem");
			if (auto title = Data::GetWString(packet, "caption")) caption = title;
			if (install)
			{
				install->notes = Data::GetWString(packet, "notes");
				install->restart = Data::GetBool(packet, "restart");
			}
			return Data::GetUInt32(packet, "error");
		}
		else if (progress) progress(Data::GetFloat32(packet, "progress"));
		else return kInvalidData;
	}
}

// Detection and check scripts run before elevation, in the session and account of the person installing.
UInt32 RunUserScript(const Install & install, WString::View script, WString & output)
{
	wchar_t temp[MAX_PATH + 1];
	GUID guid;
	wchar_t id[39];
	auto length = GetTempPathW(MAX_PATH, temp);
	if (!length || length > MAX_PATH || FAILED(CoCreateGuid(&guid))) return Platform::kWriteFailed;
	StringFromGUID2(guid, id, GetArraySize(id));
	auto path = File::CorrectStrokes(Join(WString::View(temp, length), L"setup-", WString::View(id + 1, 36), L".ps1"));
	if (!File::Save(path, Data::EncodeUTF8(Join(L"\ufeff[Console]::OutputEncoding = New-Object Text.UTF8Encoding $false\r\n", script)))) return Platform::kWriteFailed;
	WString problem;
	auto error = Platform::RunPowerShell(path, ScriptEnvironment(install), problem, &output);
	System::Delete(path);
	return error;
}

UInt32 SendResult(HANDLE pipe, UInt32 error, const WString & problem, WString::View caption = {}, const Install * install = nullptr)
{
	Data::PropertySet packet;
	if (install)
	{
		Data::SetWString(packet, "notes", install->notes);
		Data::SetBool(packet, "restart", install->restart);
	}
	Data::SetBool(packet, "result", true);
	Data::SetUInt32(packet, "error", error);
	Data::SetWString(packet, "problem", problem);
	if (caption) Data::SetWString(packet, "caption", caption);
	return SendPacket(pipe, packet);
}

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

// Remembers which folders do not exist yet, so uninstall removes only the ones setup created. Folders inside the
// vendor's own folder count as ours even when an earlier installer created them.
void RecordFolders(Array<WString> & folders, WString::View file, WString::View vendor_folder)
{
	auto folder = WString(File::RemoveTrailingStroke(File::SplitFilename(file).a));
	while (folder.GetSize() > 3 && (!File::Exists(folder) || (folder.GetSize() > vendor_folder.size && Left(ToView(folder), vendor_folder.size) == vendor_folder)))
	{
		if (!Search(folders, folder)) folders.Push(folder);
		folder = WString(File::RemoveTrailingStroke(File::SplitFilename(folder).a));
	}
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
	return bytes && Data::kPropertySetFormat->Decode(bytes, receipt) && Data::GetInt32(receipt, "format") == kReceiptVersion;
}

UInt32 Installer::Platform::RunScript(void * pipe, const WString & folder, const Data::PropertySet & action, Key32 key, ArrayView<WString> environment, WString & problem)
{
	problem = Data::GetWString(action, "name");
	// Keep the temporary script beside the protected receipt. Windows PowerShell needs a BOM for UTF-8.
	auto path = Join(folder, L"action-", ToWString(System::GetProcessID()), L".ps1");
	auto bytes = Data::EncodeUTF8(Join(L"\ufeff", Data::GetWString(action, key)));
	if (auto error = WriteFileAt(path, bytes)) return error;
	UInt32 error;
	if (Data::GetBool(action, "elevated")) error = RunPowerShell(path, environment, problem);
	else
	{
		// The worker owns the protected file until the original process acknowledges execution.
		Data::PropertySet request, reply;
		Data::SetWString(request, "script", path);
		Data::SetWString(request, "problem", problem);
		Data::SetWStringArray(request, "environment", environment);
		error = SendPacket(pipe, request);
		if (!error) error = ReceivePacket(pipe, reply);
		if (!error)
		{
			problem = Data::GetWString(reply, "problem");
			error = Data::GetUInt32(reply, "error");
		}
	}
	System::Delete(path);
	return error;
}

namespace Installer::Platform
{
static UInt32 InstallPayload(HANDLE pipe, Install & install, WString & problem)
{
	const auto & package = install.package;
	auto id = GetUTF8String(package, "app_id");
	auto folder = Join(GetSystemLocation(L"ProgramFiles"), L"/", Data::GetWString(package, "vendor"), L"/Installer/", id, L"/");
	auto vendor_folder = Join(GetSystemLocation(L"ProgramFiles"), L"/", Data::GetWString(package, "vendor"), L"/");
	auto receipt_path = Join(folder, kReceipt);
	Data::PropertySet receipt;
	Array<WString> obsolete;
	if (File::Exists(receipt_path))
	{
		problem = receipt_path;
		if (!ReadReceipt(receipt_path, receipt)) return kInvalidData;
		if (!install.next_file && !install.cleaned)
		{
			install.folders = Data::GetWStringArray(receipt, "folders");
			for (auto & path : Data::GetWStringArray(receipt, "files"))
			{
				if (!Data::GetBool(package, "remove_previous")) install.installed.Push(path);
				else obsolete.Push(path);
			}
		}
	}
	if (!install.cleaned)
	{
		for (auto & target : Data::GetWStringArray(package, "remove"))
		{
			// A location that was not found leaves nothing to remove there.
			auto path = File::CorrectStrokes(ExpandPath(install, target));
			if (!System::IsAbsolutePath(path)) continue;
			Record(obsolete, path);
		}
		// Look for files in use before deleting anything, so stopping here leaves the installed version working.
		for (auto & path : obsolete)
		{
			problem = path;
			if (IsInUse(path)) return ERROR_SHARING_VIOLATION;
		}
		for (auto & path : obsolete)
		{
			problem = path;
			if (auto error = RemoveTree(path)) return error;
		}
		install.cleaned = true;
	}

	auto files = Data::GetPropertySetArray(package, "files");
	auto count = files.size;
	UInt last_percent = 0;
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
		auto version = (UInt64(Data::GetUInt32(entry, "version_high")) << 32) | Data::GetUInt32(entry, "version_low");
		if (version && GetFileVersion(path) > version) continue;
		RecordFolders(install.folders, path, vendor_folder);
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
		if (!Data::GetBool(entry, "keep")) Record(install.installed, problem);
		auto progress = Float32(install.next_file + 1) / Float32(count + 1);
		if (UInt(progress * 100) != last_percent)
		{
			last_percent = UInt(progress * 100);
			Data::PropertySet packet;
			Data::SetFloat32(packet, "progress", progress);
			if (auto error = SendPacket(pipe, packet)) return error;
		}
	}

	Sort(install.folders, [](const WString & a, const WString & b) { return a.GetSize() > b.GetSize(); });
	for (auto & path : install.folders) RemoveEmptyFolder(path);

	auto uninstaller = Join(folder, kUninstallerExe);
	problem = uninstaller;
	Data::Archive unpacked_uninstaller;
	if (!Platform::DecompressSolid(Resource(kUninstaller), unpacked_uninstaller)) return kInvalidData;
	if (auto error = WriteFileAt(uninstaller, unpacked_uninstaller)) return error;
	Data::SetInt32(receipt, "format", kReceiptVersion);
	Data::SetWString(receipt, "product", Data::GetWString(package, "product"));
	Data::SetWString(receipt, "vendor", Data::GetWString(package, "vendor"));
	Data::SetWStringArray(receipt, "files", install.installed);
	Data::SetWStringArray(receipt, "folders", install.folders);
	auto save_receipt = [&]()
	{
		problem = receipt_path;
		return WriteFileAt(receipt_path, Data::EncodePropertySet(Data::kPropertySetFormat, receipt));
	};
	if (auto error = save_receipt()) return error;
	if (auto error = Platform::RegisterUninstall(package, id, uninstaller))
	{
		problem = L"Uninstall registration";
		return error;
	}
	if (auto inno_id = Data::GetWString(package, "replaces_inno")) RemoveInnoRegistration(inno_id);
	auto environment = ScriptEnvironment(install);
	for (auto & action : Data::GetPropertySetArray(package, "custom"))
	{
		if (!ShouldRunAction(install, action)) continue;
		auto error = RunScript(pipe, folder, action, "install", environment, problem);
		if (error == kRestartRequired) install.restart = true;
		else if (error && Data::GetBool(action, "required", true)) return error;
		else if (error)
		{
			install.notes.Append(Join(Data::GetWString(action, "desc"), L": ", problem, L"\n"));
			continue;
		}
		auto script = Data::GetWString(action, "uninstall");
		if (!script) continue;

		// Preserve earlier actions on upgrade, replacing cleanup for an action that ran again.
		auto actions = Data::AcquirePropertySetArray(receipt, "custom");
		auto action_id = Data::GetKey32(action, "id");
		for (UInt i = 0; i < actions->value.GetSize(); ++i)
		{
			if (Data::GetKey32(actions->value[i], "id") != action_id) continue;
			actions->value.Remove(i);
			break;
		}
		auto saved = Data::AddPropertySet(actions);
		Data::SetKey32(saved, "id", action_id);
		Data::SetWString(saved, "name", Data::GetWString(action, "name"));
		Data::SetWString(saved, "uninstall", script);
		Data::SetBool(saved, "elevated", Data::GetBool(action, "elevated"));
		Data::SetBool(saved, "required", Data::GetBool(action, "required", true));
		Data::SetWStringArray(saved, "environment", environment);
		if (auto error = save_receipt()) return error;
	}
	return 0;
}

void InstallWorker(WString::View channel, const Reference<Data::PropertySet> & package)
{
	auto pipe = ConnectWorker(channel);
	if (!pipe) return;
	Install install;
	install.package = package;
	Data::PropertySet choices;
	if (!ReceivePacket(pipe, choices))
	{
		LoadDetected(install, choices);
		LoadChoices(install, choices);
		// A retry resumes the same selection and file cursor without another UAC prompt.
		do
		{
			WString problem;
			auto error = InstallPayload(pipe, install, problem);
			if (SendResult(pipe, error, problem, {}, &install) || !CanRetryInstall(error)) break;
		} while (!ReceivePacket(pipe, choices));
	}
	CloseHandle(pipe);
}

UInt32 InstallFiles(Install & install, Function<void(Float32)> progress, WString & problem)
{
	Data::PropertySet choices;
	if (!install.worker_pipe)
	{
		SaveChoices(install, choices);
		SaveDetected(install, choices);
	}
	WString caption;
	auto error = RunElevated(install.worker_pipe, choices, progress, problem, caption, &install);
	if (!error) progress(1);
	if (install.worker_pipe && !CanRetryInstall(error))
	{
		CloseHandle(install.worker_pipe);
		install.worker_pipe = nullptr;
	}
	return error;
}

bool DetectLocation(const Install & install, const Data::PropertySet & location, WString & path)
{
	return RunUserScript(install, Data::GetWString(location, "detect"), path) == 0;
}

WString CheckLocation(const Install & install, const Data::PropertySet & location)
{
	WString message;
	return RunUserScript(install, Data::GetWString(location, "check"), message) ? WString() : message;
}

// Setup.exe --silent [--components "A,B"] [--actions "C,D"] [--log file]
// Without --components the defaults are installed. Exit codes: 0 done, 3010 done and restart, 1 failed.
Int32 InstallSilently(const Data::PropertySet & args, const Reference<Data::PropertySet> & package)
{
	Install install;
	install.package = package;
	DetectLocations(install);
	Data::PropertySet choices;
	WString log;
	auto select = [&](Key32 arg, Key32 list, Key32 section, CString::View flag) -> bool
	{
		if (!args.QueryProperty<Data::CStringProperty>(arg)) return true;
		auto target = Data::AcquirePropertySet(choices, section);
		auto entries = Data::GetPropertySetArray(package, list);
		for (auto & entry : entries) Data::SetBool(target, Data::GetKey32(entry, "id"), false);
		for (auto name : Split(Data::GetCString(args, arg), ','))
		{
			if (!Trim(name) || Trim(name) == "none") continue;
			bool known = false;
			for (auto & entry : entries) known |= Data::GetKey32(entry, "id") == Key32(Trim(name));
			if (!known)
			{
				log.Append(Join(L"Unknown name in ", ToWString(flag), L": ", ToWString(name), L"\n"));
				return false;
			}
			Data::SetBool(target, Key32(Trim(name)), true);
		}
		return true;
	};
	UInt32 error = kInvalidData;
	if (select("components", "components", "components", "--components") && select("actions", "custom", "custom", "--actions"))
	{
		LoadChoices(install, choices);
		for (auto & location : Data::GetPropertySetArray(package, "locations"))
		{
			auto name = Data::GetWString(location, "name");
			log.Append(Join(name, L" = ", Data::GetBool(location, "missing") ? WString(L"(not found)") : ResolveLocation(install, name), L"\n"));
		}
		for (auto & entry : Data::GetPropertySetArray(package, "components"))
		{
			if (IsAvailable(install, Data::GetKey32(entry, "id")) && Search(install.selected, Data::GetKey32(entry, "id"))) log.Append(Join(L"+ ", Data::GetWString(entry, "name"), L"\n"));
		}
		log.Append(CheckLocations(install));
		WString problem;
		error = InstallFiles(install, [](Float32) {}, problem);
		log.Append(install.notes);
		if (error) log.Append(Join(L"\nInstallation failed.\n", problem, L"\n", Installer::ErrorMessage(error)));
		else log.Append(install.restart ? L"\nInstalled. Restart required." : L"\nInstalled.");
	}
	if (auto path = GetUTF8String(args, "log")) File::Save(File::CorrectStrokes(path), Data::EncodeUTF8(log));
	return error ? 1 : install.restart ? Int32(kRestartRequired) : 0;
}

UInt32 UninstallWithElevation(WString::View channel, const Function<UInt32(void *, WString &, WString &)> & uninstall, WString & problem, WString & caption)
{
	Data::PropertySet request;
	if (channel)
	{
		auto pipe = ConnectWorker(channel);
		if (!pipe) return kInvalidData;
		if (!ReceivePacket(pipe, request))
		{
			auto error = uninstall(pipe, problem, caption);
			SendResult(pipe, error, problem, caption);
		}
		CloseHandle(pipe);
		return 0;
	}
	HANDLE pipe = nullptr;
	auto error = RunElevated(pipe, request, {}, problem, caption);
	if (pipe) CloseHandle(pipe);
	return error;
}
}

Installer::Install::~Install()
{
	if (worker_pipe) CloseHandle(worker_pipe);
}
